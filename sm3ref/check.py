# SPDX-License-Identifier: MIT
"""合法な命令の組み合わせをバイトコードにし、同じ入力を比較する。"""

import argparse
from collections import Counter
from dataclasses import dataclass
import math
from pathlib import Path
import random
import subprocess
import sys

from reference import Op, Reg, PP, SAT, decode, execute, float_word, saturate, word_float

R, V, C, A, O, I, B, AL, P = (
    Reg.R, Reg.V, Reg.C, Reg.A, Reg.O, Reg.I, Reg.B, Reg.AL, Reg.P
)
POS, TEX = 0, 5
DATA = (.3125, .5, .125, .6875)
BASIS = ((.25, .5, .75, .875), (-.25, .125, -.5, .25),
         (.625, -.125, .375, -.25), (.875, .75, .625, .5))
ZERO = (0., 0., 0., 0.)
PROFILES = ("vs11", "vs20", "vs21", "vs30", "ps11", "ps12", "ps13", "ps14", "ps20", "ps21", "ps30")


def reg(file, index):
    return 0x80000000 | ((file & 7) << 28) | ((file & 24) << 8) | index


def dst(file, index=0, mask=15, modifier=0, shift=0):
    return reg(file, index) | mask << 16 | modifier << 20 | (shift & 15) << 24


def src(file, index=0, swizzle="xyzw", modifier=0, *, offset=None):
    swizzle = swizzle * 4 if len(swizzle) == 1 else swizzle
    pattern = sum("xyzw".index(lane) << (2*i) for i, lane in enumerate(swizzle))
    words = (reg(file, index) | pattern << 16 | modifier << 24,)
    return words if offset is None else (words[0] | 0x2000, *offset)


class Code:
    def __init__(self, profile):
        self.profile = profile
        self.pixel = profile.startswith("ps")
        self.major = int(profile[-2])
        self.version = (0xffff0000 if self.pixel else 0xfffe0000) | self.major << 8 | int(profile[-1])
        self.body = []

    def emit(self, op, dest=None, *args, control=0, pred=(), coissue=False, relative=()):
        words = ([] if dest is None else [dest, *relative]) + list(pred)
        if relative:
            words[0] |= 0x2000
        for arg in args:
            words.extend(arg)
        flags = (bool(pred) << 28) | (coissue << 30)
        length = len(words) << 24 if self.major > 1 else 0
        self.body.append((int(op) | control << 16 | length | flags, *words))

    def dcl(self, file, index, usage, usage_index=0):
        self.emit(Op.DCL, 0x80000000 | usage_index << 16 | usage, (dst(file, index),))

    def def_(self, index, values):
        self.emit(Op.DEF, dst(C, index), tuple(map(float_word, values)))

    def defi(self, index, count, start=0, step=0):
        self.emit(Op.DEFI, dst(I, index), tuple(x & 0xffffffff for x in (count, start, step, 0)))

    def defb(self, index, value):
        self.emit(Op.DEFB, dst(B, index), (int(value),))

    def tokens(self):
        return (self.version, *(w for instruction in self.body for w in instruction), int(Op.END))


@dataclass
class Case:
    name: str
    code: Code
    constants: tuple = BASIS
    data: tuple = DATA
    observation: str = ""
    address: str = "nearest"
    texcoord_mask: int = 15
    coissue_order: str = "snapshot"
    windows: bool = False
    fog: bool = False

    def expected(self, partial="full"):
        shader = decode(self.code.tokens())
        inputs = (self.data, self.data[::-1]) if shader.pixel else (ZERO, self.data)
        coord = tuple(x if self.texcoord_mask & (1 << i) else float(i == 3)
                      for i, x in enumerate(self.data))
        values = execute(shader, self.constants, inputs, texcoords=(coord,),
                         constant_limit=None if shader.pixel else 256,
                         address=self.address, partial=partial,
                         coissue_order=self.coissue_order)
        output = ((R, 0) if shader.major == 1 else (Reg.COLOR, 0)) if shader.pixel else (
            O, int(shader.major == 3))
        color = values[output]
        if shader.pixel and shader.major == 1:
            # 最終色を飽和させてから、試験の白いフォグを混ぜる。
            color = tuple(saturate(x) for x in color)
        if self.fog:
            color = tuple(.5 * (1. + x) for x in color[:3]) + color[3:]
        return color

    def record(self):
        vs, ps = ((vs_pass(self.code.major, texcoord_mask=self.texcoord_mask, fog=self.fog), self.code) if self.code.pixel else
                  (self.code, ps_pass(self.code.major)))
        v, p = vs.tokens(), ps.tokens()
        words = (*v, *p, *map(float_word, self.data),
                 *(float_word(lane) for row in self.constants for lane in row))
        header = (self.name, len(v), len(p), int(self.code.pixel), len(self.constants), int(self.fog))
        return " ".join((*map(str, header), *(f"{word:08x}" for word in words)))


def vertex_program(profile, *, data=False):
    code = Code(profile)
    code.dcl(V, 0, POS)
    if data:
        code.dcl(V, 1, TEX)
    if code.major == 3:
        code.dcl(O, 0, POS)
        code.dcl(O, 1, TEX)
    return code


def position(code):
    code.emit(Op.MOV, dst(O if code.major == 3 else Reg.RASTOUT), src(V))


def output(code, value=src(R), *, mask=15):
    if code.pixel:
        file, index = (R, 0) if code.major == 1 else (Reg.COLOR, 0)
    else:
        file, index = O, int(code.major == 3)
    code.emit(Op.MOV, dst(file, index, mask), value)


def vs_pass(pixel_major, *, texcoord_mask=15, fog=False):
    code = vertex_program("vs30" if pixel_major == 3 else "vs11", data=True)
    if pixel_major == 3:
        code.dcl(O, 2, TEX, 1)
    position(code)
    if fog:
        code.emit(Op.MOV, dst(Reg.RASTOUT, 1), src(V, swizzle="z"))
    if texcoord_mask:
        output(code, src(V, 1), mask=texcoord_mask)
    if pixel_major == 3:
        code.emit(Op.MOV, dst(O, 2), src(V, 1, "wzyx"))
    return code


def ps_pass(vertex_major):
    code = Code("ps30" if vertex_major == 3 else "ps20")
    file = V if vertex_major == 3 else A
    code.dcl(file, 0, TEX if vertex_major == 3 else 0)
    output(code, src(file))
    return code


def arithmetic(profile, rng, number):
    pixel, major = profile.startswith("ps"), int(profile[-2])
    code = Code(profile) if pixel else vertex_program(profile)
    limits = (0, 17) if pixel and major == 1 else (-8, 9)
    rows = tuple(tuple(rng.randrange(*limits) / 16 for _ in range(4)) for _ in range(4))
    if not pixel:
        position(code)
    for i in range(2 if pixel and major == 1 and profile != "ps14" else 4):
        code.emit(Op.MOV, dst(R, i), src(C, i))
    if profile == "ps11":
        # RGB とアルファの組を固定し、レジスター・修飾子・定数を変える。
        dest = rng.randrange(2)
        rgb = src(R, 1 - dest, rng.choice(("xyzw", "w")), rng.choice((0, 1, 2)))
        code.emit(rng.choice((Op.ADD, Op.MUL)), dst(R, dest, mask=7), rgb, src(R, dest))
        code.emit(Op.MOV, dst(R, dest, mask=8), src(R, 1 - dest, "w"), coissue=True)
    elif pixel and major == 1:
        ops = (Op.ADD, Op.MUL, Op.MOV, Op.MAD)
        if profile == "ps14":
            ops += (Op.CMP, Op.DP3, Op.DP4, Op.LRP)
        for step in range(3):
            op = rng.choice(ops)
            arity = 1 if op == Op.MOV else 3 if op in (Op.MAD, Op.LRP, Op.CMP) else 2
            few = profile != "ps14"
            mask = 7 if op in (Op.DP3, Op.DP4) else rng.choice((7, 8, 15))
            # bias と bx2 の定義域を初期値の [0, 1] に限る。
            modifiers = (0, 1, 2, 3, 4, 5) if step == 0 else (0, 1)
            if mask == 15:
                modifiers += (6,)
            if not few:
                modifiers += (7, 8)
            swizzles = ("xyzw", "w") if few else ("xyzw", "x", "y", "z", "w")
            sources = tuple(src(R, i, rng.choice(swizzles), rng.choice(modifiers))
                            for i in range(2 if few else 4))
            operands = tuple(rng.choice(sources) for _ in range(arity))
            dest = rng.randrange(2 if few else 4)
            code.emit(op, dst(R, dest, mask,
                              rng.choice((0, 0, SAT)), rng.choice((0, 0, 1, -1))), *operands)
    else:
        ops = {Op.MOV: 1, Op.ADD: 2, Op.MUL: 2, Op.MAD: 3,
               Op.DP3: 2, Op.DP4: 2, Op.MIN: 2, Op.MAX: 2, Op.FRC: 1}
        if pixel:
            ops[Op.LRP] = 3
        else:
            if major >= 2:
                ops[Op.ABS] = 1
        if pixel:
            ops[Op.CMP] = 3
        if not pixel:
            ops.update({Op.SLT: 2, Op.SGE: 2})
        for _ in range(rng.randint(3, 8)):
            op = rng.choice(tuple(ops))
            mod = rng.choice((0, 0, SAT, PP, SAT | PP)) if pixel else (
                rng.choice((0, SAT)) if major == 3 else 0)
            swizzles = ("xyzw", "x", "y", "z", "w", "wzyx", "yzxw", "zxyw")
            if not pixel or major == 3:
                swizzles += ("zzxy",)
            mask = rng.randrange(1, 16)
            if op == Op.FRC:
                mod = 0
                if major == 1:
                    mask = rng.choice((2, 3))
            modifiers = (0, 1, 11, 12) if major == 3 else (0, 1)
            sources = tuple(src(R, i, rng.choice(swizzles), rng.choice(modifiers))
                            for i in range(4))
            dest = rng.randrange(4)
            if op == Op.LRP:
                # Windows の検証器が受け付ける別々のレジスターを選ぶ。
                args = rng.sample([operand for i, operand in enumerate(sources) if i != dest], 3)
            else:
                args = tuple(rng.choice(sources) for _ in range(ops[op]))
            code.emit(op, dst(R, dest, mask, mod), *args)
    value = src(R, dest)
    if pixel and major == 1:
        encode_ps1(code, value)
        rows += ((1/64,)*4, (.5,)*4)
    else:
        output(code, value)
    return Case(f"{profile}-alu-{number:04d}", code, rows)


def flow(profile, rng, number):
    pixel = profile == "ps30"
    code = Code(profile) if pixel else vertex_program(profile)
    count = rng.randrange(6)
    initial = rng.randrange(-2, 3) / 16
    threshold = rng.randrange(-1, 7) / 16
    branch = rng.randrange(-2, 3) / 16
    rows = ((initial,)*4, (threshold,)*4, (1/16,)*4, (branch,)*4, *BASIS)
    code.defi(0, count)
    if not pixel:
        position(code)
    code.emit(Op.MOV, dst(R), src(C))
    code.emit(Op.MOV, dst(R, 1), src(C, 4))
    code.emit(Op.REP, None, src(I))
    code.emit(Op.ADD, dst(R, mask=8), src(R), src(C, 2))
    code.emit(Op.SETP, dst(P, mask=8), src(R, swizzle="w"), src(C, 1, "w"), control=1)
    code.emit(Op.BREAKP, None, src(P, swizzle="w"))
    code.emit(Op.IFC, None, src(R, swizzle="w"), src(C, 3, "w"), control=1)
    code.emit(Op.MAD, dst(R, mask=7), src(R), src(C, 7), src(R, 1))
    code.emit(Op.ELSE)
    code.emit(Op.ADD, dst(R, mask=7), src(R), src(C, 6))
    code.emit(Op.ENDIF)
    code.emit(Op.ENDREP)
    output(code)
    return Case(f"{profile}-flow-{number:04d}", code, rows)


def encode_ps1(code, value=src(R)):
    # 色にする前に入力を縮め、負値や 1 を超えた成分を観測できるようにする。
    # Windows の PS 1.x の最終色と同じ範囲に明示的に収める。
    code.emit(Op.MAD, dst(R, modifier=SAT), value, src(C, 4), src(C, 5))


def targeted():
    for profile in PROFILES:
        pixel, major = profile.startswith("ps"), int(profile[-2])
        code = Code(profile) if pixel else vertex_program(profile)
        if not pixel:
            position(code)
        output(code, src(C))
        yield Case(f"{profile}-copy", code)

        if major >= 2:
            for op, values in (
                (Op.NRM, ((-.5, .25, -.125, -.75), (0., 0., 0., 0.), (0., 0., 0., .5))),
                (Op.RCP, ((-.5,)*4, ZERO, (-0.,)*4)),
                (Op.RSQ, ((-.25,)*4, ZERO, (-0.,)*4)),
                (Op.POW, ((-.5,)*4, ZERO, (-0.,)*4)),
            ):
                for n, value in enumerate(values):
                    code = Code(profile) if pixel else vertex_program(profile)
                    if not pixel:
                        position(code)
                    code.emit(Op.MOV, dst(R, 1), src(C))
                    args = (src(R, 1),) if op == Op.NRM else (src(R, 1, "x"),)
                    if op == Op.POW:
                        args += (src(C, 1, "x"),)
                    code.emit(op, dst(R), *args)
                    output(code)
                    ambiguous = ("fp-zero" if n and (op in (Op.RCP, Op.RSQ) or
                                 (op == Op.POW and not pixel and n == 2)) else "")
                    yield Case(f"{profile}-{op.name.lower()}-{n}", code,
                               (value, (-2.,)*4 if n != 1 else ZERO),
                               observation=ambiguous, windows=True)
            for sign, zero in (("pos", 0.), ("neg", -0.)):
                for exponent in (-2., 0., 2.):
                    code = Code(profile) if pixel else vertex_program(profile)
                    if not pixel:
                        position(code)
                    code.emit(Op.MOV, dst(R, 1), src(C))
                    code.emit(Op.POW, dst(R), src(R, 1, "x"), src(C, 1, "x"))
                    # 頂点補間の前に有限値で符号と大きさを確認する。
                    code.emit(Op.MIN, dst(R), src(R), src(C, 2))
                    output(code)
                    yield Case(f"{profile}-pow-zero-{sign}-{int(exponent)}", code,
                               ((zero,)*4, (exponent,)*4, (4.,)*4), windows=True)

            if pixel:
                code = Code(profile)
                code.emit(Op.MOV, dst(R, 1), src(C))
                code.emit(Op.POW, dst(R), src(R, 1, "x"), src(C, 1, "x"))
                code.emit(Op.MUL, dst(R), src(R), src(C, 0))
                output(code)
                yield Case(f"{profile}-pow-zero-times-zero", code, (ZERO, (-2.,)*4),
                           windows=True)
            if major == 3:
                code = Code(profile) if pixel else vertex_program(profile)
                if not pixel:
                    position(code)
                code.emit(Op.MOV, dst(R, 1), src(C))
                code.emit(Op.MOV, dst(R, 2), src(C, 1))
                code.emit(Op.ADD, dst(R), src(R, 1, "wzyx", 11), src(R, 2, "xzyw", 12))
                output(code)
                yield Case(f"{profile}-abs-negate-swizzle", code)

    for profile in ("ps11", "ps12", "ps13"):
        code = Code(profile)
        code.emit(Op.MOV, dst(R, 1), src(C))
        code.emit(Op.MUL, dst(R, 0, 7), src(R, 1, modifier=2), src(C, 1))
        code.emit(Op.MOV, dst(R, 0, 8), src(R, 1, "w", 6), coissue=True)
        encode_ps1(code)
        yield Case(f"{profile}-coissue", code, (*BASIS, (.25,)*4, (.5,)*4), windows=True)

        code = Code(profile)
        code.emit(Op.MOV, dst(R), src(C))
        code.emit(Op.MOV, dst(R, mask=7), src(C, 1))
        code.emit(Op.MOV, dst(R, mask=8), src(R, swizzle="z"), coissue=True)
        yield Case(f"{profile}-coissue-blue", code,
                   (BASIS[0], (.125, .25, .5, .875)), windows=True, coissue_order="serial")

        code = Code(profile)
        code.emit(Op.TEXCOORD, dst(A))
        code.emit(Op.MOV, dst(R), src(A))
        yield Case(f"{profile}-texcoord", code, data=(-.25, .5, 1.25, .75),
                   windows=True)

        code = Code(profile)
        code.emit(Op.TEXCOORD, dst(A))
        encode_ps1(code, src(A))
        for suffix, w, mask in (("w-negative", -.25, 15), ("w-large", 1.25, 15),
                                ("no-w", .75, 7), ("absent", .75, 0)):
            yield Case(f"{profile}-texcoord-{suffix}", code, (*BASIS, (.25,)*4, (.5,)*4),
                       data=(-.25, .5, 1.25, w), texcoord_mask=mask,
                       windows=True, observation="" if mask else "varying-default")

    for profile in ("ps11", "ps12", "ps13", "ps14"):
        code = Code(profile)
        code.emit(Op.ADD, dst(R), src(C), src(C))
        for fog in (False, True):
            suffix = "-fog" if fog else ""
            yield Case(f"{profile}-rt-color-range{suffix}", code, ((-.5, -.125, .25, .75),),
                       fog=fog, windows=True)

        for local in (False, True):
            code = Code(profile)
            data = (2., -2., 1.125, -.125)
            if local:
                code.def_(0, data)
            code.emit(Op.MOV, dst(R), src(C))
            encode_ps1(code)
            yield Case(f"{profile}-{'def' if local else 'api'}-range", code,
                       (BASIS[0] if local else data, *BASIS[1:], (.25,)*4, (.5,)*4), windows=True)

    for suffix, swizzle, modifier, mask in (("xyz", "xyzw", 0, 7), ("xyw", "xyww", 0, 7),
                                            ("project", "xyww", 10, 3)):
        code = Code("ps14")
        if modifier:
            code.emit(Op.MOV, dst(R, 1), src(C))
            code.emit(Op.PHASE)
        code.emit(Op.TEXCOORD, dst(R, mask=mask), src(A, swizzle=swizzle, modifier=modifier))
        code.emit(Op.MOV, dst(R, mask=15 ^ mask), src(C))
        encode_ps1(code)
        yield Case(f"ps14-texcrd-{suffix}", code, (*BASIS, (.25,)*4, (.5,)*4),
                   data=(-.25, .5, 1.25, .5), windows=True)

    for profile in ("ps20", "ps30"):
        code = Code(profile)
        code.emit(Op.MOV, dst(R, 0, modifier=PP), src(C))
        output(code)
        yield Case(f"{profile}-pp-round", code, ((.33333, .123456, .98765, -.012345),),
                   observation="pp-precision")

    for profile in ("vs11", "vs20", "vs30"):
        major = int(profile[-2])
        for suffix, address in (("ordinary", (-1.6, .4, 1.6, 2.4)), ("tie", (-1.5, -.5, .5, 1.5)),
                                ("low", (-9., -9., -9., -9.)), ("high", (247., 248., 249., 246.))):
            code = vertex_program(profile)
            position(code)
            bank = [tuple([i / 256] * 4) for i in range(256)]
            bank[0] = address
            legacy = major == 1
            relative = Reg.A
            if legacy:
                code.emit(Op.MOV, dst(A, mask=1), src(C, swizzle="x"))
            else:
                code.emit(Op.MOVA, dst(A), src(C))
            for i, lane in enumerate("xyzw"):
                offset = () if legacy else src(relative, swizzle=lane)
                base = 8 + i if legacy else 8
                code.emit(Op.MOV, dst(R, mask=1 << i), src(C, base, offset=offset))
            output(code)
            yield Case(f"{profile}-address-{suffix}", code, tuple(bank),
                       address="floor" if legacy else "nearest", windows=True)

    for profile in ("vs20", "vs30", "ps30"):
        pixel = profile.startswith("ps")
        code = Code(profile) if pixel else vertex_program(profile)
        code.defi(0, 3, 1, 2)
        code.defb(0, True)
        code.defb(1, False)
        if not pixel:
            position(code)
        code.emit(Op.MOV, dst(R), src(C, 6))
        code.emit(Op.LOOP, None, src(AL), src(I))
        code.emit(Op.ADD, dst(R), src(R), src(C, 0, offset=src(AL))
                  if not pixel else src(C, 1))
        code.emit(Op.ENDLOOP)
        code.emit(Op.CALLNZ, None, src(Reg.LABEL), src(B, 1))
        code.emit(Op.CALLNZ, None, src(Reg.LABEL), src(B))
        code.emit(Op.CALL, None, src(Reg.LABEL, 1))
        output(code)
        code.emit(Op.RET)
        code.emit(Op.LABEL, None, src(Reg.LABEL))
        code.emit(Op.ADD, dst(R), src(R), src(C, 2))
        code.emit(Op.RET)
        code.emit(Op.LABEL, None, src(Reg.LABEL, 1))
        code.emit(Op.MUL, dst(R), src(R), src(C, 4))
        code.emit(Op.RET)
        yield Case(f"{profile}-loop-call", code, (*BASIS, (.5,)*4, BASIS[0], ZERO), windows=True)

    for profile in ("vs30", "ps30"):
        pixel = profile.startswith("ps")
        code = Code(profile) if pixel else vertex_program(profile)
        code.defi(0, 4, 1, 2)
        code.defi(1, 2)
        if not pixel:
            position(code)
        code.emit(Op.MOV, dst(R), src(C, 0))
        code.emit(Op.LOOP, None, src(AL), src(I))
        code.emit(Op.REP, None, src(I, 1))
        code.emit(Op.ADD, dst(R), src(R), src(C, offset=src(AL))
                  if not pixel else src(C, 1))
        code.emit(Op.BREAKC, None, src(R, swizzle="y"), src(C, 1, "y"), control=1)
        code.emit(Op.MUL, dst(R, mask=4), src(R), src(C, 2))
        code.emit(Op.ENDREP)
        code.emit(Op.ENDLOOP)
        output(code)
        yield Case(f"{profile}-loop-rep-break", code, (*BASIS, *BASIS))

        code = Code(profile) if pixel else vertex_program(profile)
        if not pixel:
            position(code)
        code.emit(Op.MOV, dst(R), src(C))
        code.emit(Op.MOV, dst(R, 1), src(C, 1))
        code.emit(Op.SETP, dst(P), src(R, 1), src(C, 2), control=1)
        code.emit(Op.MOV, dst(R, mask=7, modifier=SAT), src(C, 2), pred=src(P, swizzle="xyzw"))
        code.emit(Op.MAD, dst(R, mask=10), src(R), src(R, 1), src(C, 3),
                  pred=src(P, swizzle="w", modifier=13))
        output(code)
        yield Case(f"{profile}-predicate", code, windows=True)

    for profile in ("vs11", "vs20", "vs30"):
        code = vertex_program(profile)
        position(code)
        code.emit(Op.MOV, dst(R, 1), src(C, 4))
        code.emit(Op.M4X4, dst(R), src(R, 1), src(C))
        output(code)
        yield Case(f"{profile}-matrix", code, (*BASIS, DATA), windows=True)

    nested = (("inline", 1, 1), ("call", 1, 1), ("call", 2, 2), ("call", 2, 0),
              ("callnz-true", 2, 2), ("callnz-false", 2, 2))
    # VS 2.0 の LOOP は一段まで。CALL 内では呼び出し元の aL を読む。
    for profile, shapes in (("vs20", (("inherit", 2, 0),)), ("vs21", (("call", 2, 2),)),
                            ("vs30", nested)):
        for form, outer_count, inner_count in shapes:
            code = vertex_program(profile)
            code.defi(0, outer_count, 2, 1)
            if form != "inherit":
                code.defi(1, inner_count, 4, 1)
            if form.startswith("callnz-"):
                code.defb(0, form == "callnz-true")
            position(code)
            code.emit(Op.MOV, dst(R), src(C))
            code.emit(Op.LOOP, None, src(AL), src(I))
            code.emit(Op.ADD, dst(R, mask=1), src(R), src(C, offset=src(AL)))
            if form == "inline":
                code.emit(Op.LOOP, None, src(AL), src(I, 1))
                code.emit(Op.ADD, dst(R, mask=2), src(R), src(C, offset=src(AL)))
                code.emit(Op.ENDLOOP)
            elif form in ("call", "inherit"):
                code.emit(Op.CALL, None, src(Reg.LABEL))
            else:
                code.emit(Op.CALLNZ, None, src(Reg.LABEL), src(B))
            code.emit(Op.ADD, dst(R, mask=4), src(R), src(C, offset=src(AL)))
            code.emit(Op.MOV, dst(R, mask=8), src(C, offset=src(AL)))
            code.emit(Op.ENDLOOP)
            output(code)
            if form != "inline":
                code.emit(Op.RET)
                code.emit(Op.LABEL, None, src(Reg.LABEL))
                if form != "inherit":
                    code.emit(Op.LOOP, None, src(AL), src(I, 1))
                code.emit(Op.ADD, dst(R, mask=2), src(R), src(C, offset=src(AL)))
                if form != "inherit":
                    code.emit(Op.ENDLOOP)
                code.emit(Op.RET)
            name = ("call-loop-address" if form == "inherit" else
                    f"{form}-nested-loop-{outer_count}-{inner_count}")
            bank = tuple((i/16,)*4 for i in range(16))
            yield Case(f"{profile}-{name}", code, bank, windows=True)

    for form in ("break", "inner", "grandchild", "inherit"):
        code = vertex_program("vs30")
        code.defi(0, 2, 2, 1)
        code.defi(1, 2, 4, 1)
        code.defi(2, 1, 7, 1)
        position(code)
        code.emit(Op.MOV, dst(R), src(C))
        code.emit(Op.LOOP, None, src(AL), src(I))
        code.emit(Op.ADD, dst(R, mask=1), src(R), src(C, offset=src(AL)))
        code.emit(Op.CALL, None, src(Reg.LABEL))
        code.emit(Op.ADD, dst(R, mask=4), src(R), src(C, offset=src(AL)))
        code.emit(Op.MOV, dst(R, mask=8), src(C, offset=src(AL)))
        code.emit(Op.ENDLOOP)
        output(code)
        code.emit(Op.RET)
        code.emit(Op.LABEL, None, src(Reg.LABEL))
        if form == "inherit":
            code.emit(Op.ADD, dst(R, mask=2), src(R), src(C, offset=src(AL)))
        else:
            code.emit(Op.LOOP, None, src(AL), src(I, 1))
            if form == "inner":
                code.emit(Op.LOOP, None, src(AL), src(I, 2))
                code.emit(Op.ADD, dst(R, mask=2), src(R), src(C, offset=src(AL)))
                code.emit(Op.ENDLOOP)
            if form == "grandchild":
                code.emit(Op.CALL, None, src(Reg.LABEL, 1))
            code.emit(Op.ADD, dst(R, mask=2), src(R), src(C, offset=src(AL)))
            if form == "break":
                code.emit(Op.BREAK)
            code.emit(Op.ENDLOOP)
        code.emit(Op.RET)
        if form == "grandchild":
            code.emit(Op.LABEL, None, src(Reg.LABEL, 1))
            code.emit(Op.LOOP, None, src(AL), src(I, 2))
            code.emit(Op.ADD, dst(R, mask=2), src(R), src(C, offset=src(AL)))
            code.emit(Op.ENDLOOP)
            code.emit(Op.RET)
        yield Case(f"vs30-call-nested-loop-{form}", code, tuple((i/16,)*4 for i in range(16)),
                   windows=True)

    code = Code("ps30")
    code.dcl(V, 0, TEX)
    code.dcl(V, 1, TEX, 1)
    code.defi(0, 1, 0, 1)
    code.defi(1, 1, 1, 1)
    code.emit(Op.LOOP, None, src(AL), src(I))
    code.emit(Op.MOV, dst(R, mask=1), src(V, offset=src(AL)))
    code.emit(Op.CALL, None, src(Reg.LABEL))
    code.emit(Op.MOV, dst(R, mask=12), src(V, offset=src(AL)))
    code.emit(Op.ENDLOOP)
    output(code)
    code.emit(Op.RET)
    code.emit(Op.LABEL, None, src(Reg.LABEL))
    code.emit(Op.LOOP, None, src(AL), src(I, 1))
    code.emit(Op.MOV, dst(R, mask=2), src(V, offset=src(AL)))
    code.emit(Op.ENDLOOP)
    code.emit(Op.RET)
    yield Case("ps30-call-nested-loop", code, windows=True)

    for predicated in (False, True):
        code = vertex_program("vs30", data=True)
        code.dcl(O, 2, TEX, 1)
        code.defi(0, 2, 0, 1)
        position(code)
        output(code, src(C, 2))
        if predicated:
            code.emit(Op.MOV, dst(R, 1), src(V, 1))
            code.emit(Op.SETP, dst(P), src(R, 1), src(C, 0), control=1)
        code.emit(Op.LOOP, None, src(AL), src(I))
        code.emit(Op.MOV, dst(O, 1), src(C, 1, offset=src(AL)),
                  pred=src(P) if predicated else (), relative=src(AL))
        code.emit(Op.ENDLOOP)
        yield Case(f"vs30-relative-output-{'pred' if predicated else 'mov'}", code, windows=True)

    for profile in ("vs20", "vs30"):
        code = vertex_program(profile, data=True)
        code.def_(4, (-.25, .25, -.5, .5))
        position(code)
        code.emit(Op.MOVA, dst(A), src(V, 1))
        for i, lane in enumerate("xyzw"):
            code.emit(Op.MOV, dst(R, mask=1 << i), src(C, 4, offset=src(A, swizzle=lane)))
        output(code)
        yield Case(f"{profile}-relative-def", code, (*BASIS, *BASIS),
                   data=(-1.8, -.25, .8, 2.2), windows=True)

    for count, start, step in ((2, 0, 1), (2, 1, -1), (0, 0, 1)):
        code = Code("ps30")
        code.dcl(V, 0, TEX)
        code.dcl(V, 1, TEX, 1)
        code.defi(0, count, start, step)
        code.emit(Op.MOV, dst(R), src(C))
        code.emit(Op.LOOP, None, src(AL), src(I))
        code.emit(Op.MAD, dst(R), src(R), src(C, 1), src(V, offset=src(AL)))
        code.emit(Op.ENDLOOP)
        output(code)
        yield Case(f"ps30-input-{count}-{start}-{step}", code, windows=True)


def choose_cases(args):
    rng = random.Random(args.seed)
    cases = list(targeted())
    if args.windows:
        cases = [c for c in cases if c.windows or c.observation or c.name.endswith("-copy")]
    for profile in PROFILES:
        cases.extend(arithmetic(profile, rng, i) for i in range(args.count))
    for profile in ("vs30", "ps30"):
        cases.extend(flow(profile, rng, i) for i in range(args.count // 3))
    if args.match:
        cases = [c for c in cases if any(term in c.name for term in args.match)]
    if not cases:
        raise ValueError("試験の対象がない")
    return cases


def close(a, b):
    if a == b or (math.isnan(a) and math.isnan(b)):
        return True
    if not math.isfinite(a) or not math.isfinite(b):
        return False
    return math.isclose(a, b, abs_tol=0.000003, rel_tol=0.000003)


def agree(case, actual):
    strict = case.expected()
    half = case.expected(partial="half")
    for expected in (strict, half):
        if all(close(a, b) for a, b in zip(actual, expected, strict=True)):
            return True
    return False


def compare_output(output, cases):
    results = {}
    for line in output.splitlines():
        if not line.startswith("result "):
            continue
        _, name, status, *words = line.split()
        if name in results:
            raise ValueError(f"結果が重複した {name}")
        results[name] = tuple(word_float(int(w, 16)) for w in words) if status == "ok" else (status, *words)
    if results.keys() != {case.name for case in cases}:
        raise ValueError("試験の一覧と結果の一覧が一致しない")
    count = Counter()
    for case in cases:
        actual = results[case.name]
        if len(actual) != 4:
            print(f"api {case.name} {' '.join(actual)}")
            result = "api"
        elif case.observation:
            print(f"observe {case.name} {case.observation} ref={case.expected()} draw={actual}")
            result = "observe"
        elif agree(case, actual):
            result = "match"
        else:
            print(f"diff {case.name} ref={case.expected()} draw={actual}")
            result = "diff"
        count[case.code.profile, result] += 1
    for profile in PROFILES:
        row = " ".join(f"{kind}={count[profile, kind]}" for kind in ("match", "diff", "observe", "api"))
        if any(count[profile, k] for k in ("match", "diff", "observe", "api")):
            print(f"{profile} {row}")
    return any(n for (_, outcome), n in count.items() if outcome in ("diff", "api"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--seed", type=int, default=20261223)
    parser.add_argument("--count", type=int, default=30, help="プロファイルごとの乱数の本数")
    parser.add_argument("--match", action="append", help="名前の部分文字列で選ぶ")
    parser.add_argument("--windows", action="store_true", help="Windows で観測する小試験を選ぶ")
    parser.add_argument("--cases", type=Path, required=True)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--read", type=Path, help="記録済みの描画結果を読む")
    modes.add_argument("--probe", type=Path, help="描画器を起動する")
    parser.add_argument("--backend", help="Nine のライブラリー、または native / warp")
    args = parser.parse_args()
    if args.count < 0:
        parser.error("--count は 0 以上")

    cases = choose_cases(args)
    args.cases.write_text("".join(case.record() + "\n" for case in cases), encoding="ascii")
    if args.probe:
        if not args.backend:
            parser.error("--probe には --backend が必要")
        result = subprocess.run([str(args.probe.resolve()), args.backend, str(args.cases)],
                                capture_output=True, text=True, timeout=240)
        print(result.stderr, file=sys.stderr, end="")
        if result.returncode:
            print(result.stdout, end="")
            return 2
        return int(compare_output(result.stdout, cases))
    if args.read:
        return int(compare_output(args.read.read_text(encoding="ascii"), cases))
    return 0


if __name__ == "__main__":
    sys.exit(main())
