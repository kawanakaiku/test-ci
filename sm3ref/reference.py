# SPDX-License-Identifier: MIT
"""Microsoft Learn の D3D9 アセンブリー仕様を使うスカラー解釈器。"""

from dataclasses import dataclass, replace
from enum import IntEnum
import math
import struct


class Op(IntEnum):
    NOP = 0
    MOV = 1
    ADD = 2
    SUB = 3
    MAD = 4
    MUL = 5
    RCP = 6
    RSQ = 7
    DP3 = 8
    DP4 = 9
    MIN = 10
    MAX = 11
    SLT = 12
    SGE = 13
    EXP = 14
    LOG = 15
    LIT = 16
    DST = 17
    LRP = 18
    FRC = 19
    M4X4 = 20
    M4X3 = 21
    M3X4 = 22
    M3X3 = 23
    M3X2 = 24
    CALL = 25
    CALLNZ = 26
    LOOP = 27
    RET = 28
    ENDLOOP = 29
    LABEL = 30
    DCL = 31
    POW = 32
    CRS = 33
    SGN = 34
    ABS = 35
    NRM = 36
    SINCOS = 37
    REP = 38
    ENDREP = 39
    IF = 40
    IFC = 41
    ELSE = 42
    ENDIF = 43
    BREAK = 44
    BREAKC = 45
    MOVA = 46
    DEFB = 47
    DEFI = 48
    TEXCOORD = 64
    EXPP = 78
    LOGP = 79
    CND = 80
    DEF = 81
    CMP = 88
    DP2ADD = 90
    SETP = 94
    BREAKP = 96
    PHASE = 0xfffd
    COMMENT = 0xfffe
    END = 0xffff


class Reg(IntEnum):
    R = 0
    V = 1
    C = 2
    A = 3   # PS では t#
    RASTOUT = 4
    ATTR = 5
    O = 6   # VS 1/2 では oT#
    I = 7
    COLOR = 8
    DEPTH = 9
    B = 14
    AL = 15
    LABEL = 18
    P = 19


SAT, PP = 1, 2
IDENTITY = (0, 1, 2, 3)
ZERO = (0.,) * 4
NAN = (math.nan,) * 4
FLOAT_MAX = float.fromhex("0x1.fffffep127")
MATRIX = {Op.M4X4: (4, 4), Op.M4X3: (4, 3), Op.M3X4: (3, 4),
          Op.M3X3: (3, 3), Op.M3X2: (3, 2)}

# (書き込み先の数、読み出し元の数)。DCL と DEF 類は別の形式。
ARITY = {op: (1, 1) for op in (
    Op.MOV, Op.MOVA, Op.RCP, Op.RSQ, Op.EXP, Op.LOG, Op.EXPP, Op.LOGP,
    Op.LIT, Op.FRC, Op.ABS, Op.NRM, Op.SGN, Op.SINCOS, Op.TEXCOORD,
)}
ARITY.update({op: (1, 2) for op in (
    Op.ADD, Op.SUB, Op.MUL, Op.DP3, Op.DP4, Op.MIN, Op.MAX, Op.SLT, Op.SGE,
    Op.DST, Op.POW, Op.CRS, Op.SETP, *MATRIX,
)})
ARITY.update({op: (1, 3) for op in (
    Op.MAD, Op.LRP, Op.CND, Op.CMP, Op.DP2ADD,
)})
ARITY.update({op: (0, 0) for op in (
    Op.NOP, Op.RET, Op.ENDLOOP, Op.ENDREP, Op.ELSE, Op.ENDIF, Op.BREAK, Op.PHASE,
)})
ARITY.update({op: (0, 1) for op in (
    Op.CALL, Op.LABEL, Op.REP, Op.IF, Op.BREAKP,
)})
ARITY.update({op: (0, 2) for op in (
    Op.CALLNZ, Op.LOOP, Op.IFC, Op.BREAKC,
)})
IMMEDIATES = {Op.DEF: 4, Op.DEFI: 4, Op.DEFB: 1}


def float_word(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


def word_float(word):
    return struct.unpack("<f", struct.pack("<I", word))[0]


def f32(value):
    try:
        return word_float(float_word(value))
    except OverflowError:
        return math.copysign(math.inf, value)


def fp16(value):
    try:
        return struct.unpack("<e", struct.pack("<e", value))[0]
    except OverflowError:
        return math.copysign(math.inf, value)


@dataclass(frozen=True)
class Operand:
    file: int
    index: int = 0
    swizzle: tuple = IDENTITY
    mask: int = 0xf
    modifier: int = 0
    shift: int = 0
    relative: object = None


@dataclass(frozen=True)
class Instruction:
    op: Op
    dst: Operand | None = None
    src: tuple = ()
    control: int = 0
    predicate: Operand | None = None
    coissue: bool = False
    literal: tuple = ()


@dataclass(frozen=True)
class Shader:
    pixel: bool
    major: int
    minor: int
    instructions: tuple


def decode(words):
    version = words[0]
    stage, major, minor = version >> 16, version >> 8 & 0xff, version & 0xff
    if (stage, major, minor) not in {
        (0xfffe, 1, 1), (0xfffe, 2, 0), (0xfffe, 2, 1), (0xfffe, 3, 0),
        (0xffff, 1, 1), (0xffff, 1, 2), (0xffff, 1, 3), (0xffff, 1, 4),
        (0xffff, 2, 0), (0xffff, 2, 1), (0xffff, 3, 0),
    }:
        raise ValueError(f"未対応のバージョン {version:08x}")
    cursor = 1
    instructions = []

    def take():
        nonlocal cursor
        if cursor >= len(words):
            raise ValueError("シェーダーの末尾が途中で切れている")
        word = words[cursor]
        cursor += 1
        return word

    def parameter(destination=False, allow_relative=True):
        word = take()
        if not word & 0x80000000:
            raise ValueError("パラメータートークンの bit 31 が 0")
        file = (word >> 28 & 7) | (word >> 8 & 24)
        index = word & 0x7ff
        if file in (11, 12, 13):
            file, index = Reg.C, index + (file - 10) * 2048
        relative = None
        if word & 0x2000:
            if not allow_relative:
                raise ValueError("アドレスのトークンに相対指定がある")
            relative = (parameter(allow_relative=False) if major >= 2
                        else Operand(Reg.A, swizzle=(0,) * 4))
        if destination:
            return Operand(file, index, mask=word >> 16 & 15,
                           modifier=word >> 20 & 15,
                           shift=((word >> 24 & 15) ^ 8) - 8, relative=relative)
        return Operand(file, index, tuple(word >> (16 + 2*i) & 3 for i in range(4)),
                       modifier=word >> 24 & 15, relative=relative)

    while cursor < len(words):
        token = take()
        op = Op(token & 0xffff)
        if op == Op.END:
            if cursor != len(words):
                raise ValueError("END の後に余分なトークン")
            return Shader(stage == 0xffff, major, minor, tuple(instructions))
        if op == Op.COMMENT:
            cursor += token >> 16 & 0x7fff
            continue
        start = cursor
        if op == Op.DCL:
            literal = (take(),)
            dst, src, predicate = parameter(True), (), None
        elif op in IMMEDIATES:
            dst = parameter(True)
            literal = tuple(take() for _ in range(IMMEDIATES[op]))
            src, predicate = (), None
        else:
            ndst, nsrc = ARITY[op]
            if op == Op.TEXCOORD and minor < 4:
                nsrc = 0
            if major == 2 and op in (Op.SINCOS, Op.SGN):
                nsrc = 3
            dst = parameter(True) if ndst else None
            # Windows のアセンブラーが出す順序は dst、p0、通常の src。
            predicate = parameter() if token & (1 << 28) else None
            src = tuple(parameter() for _ in range(nsrc))
            literal = ()
        if major >= 2 and cursor - start != (token >> 24 & 15):
            raise ValueError(f"{op.name} の長さが一致しない")
        instructions.append(Instruction(op, dst, src, token >> 16 & 7,
                                        predicate, bool(token & (1 << 30)), literal))
    raise ValueError("END がない")


def compare(control, a, b):
    return (lambda: a > b, lambda: a == b, lambda: a >= b,
            lambda: a < b, lambda: a != b, lambda: a <= b)[control - 1]()


def modify_source(src, value):
    mod = src.modifier
    if mod in (9, 10):
        divisor = value[2 if mod == 9 else 3]
        return tuple(divide(x, divisor) for x in value)
    functions = {
        0: lambda x: x,
        1: lambda x: -x,
        2: lambda x: x - .5,
        3: lambda x: .5 - x,
        4: lambda x: 2*x - 1,
        5: lambda x: 1 - 2*x,
        6: lambda x: 1 - x,
        7: lambda x: 2*x,
        8: lambda x: -2*x,
        11: abs,
        12: lambda x: -abs(x),
        13: lambda x: not x,
    }
    return tuple(functions[mod](x) for x in value)


def divide(a, b):
    if b:
        return a / b
    if not a or math.isnan(a):
        return math.nan
    return math.copysign(math.inf, a * math.copysign(1., b))


def power(a, b):
    if not a and b < 0:
        return math.inf
    try:
        return math.pow(a, b)
    except OverflowError:
        return math.inf


def saturate(x):
    return min(1., max(0., x))


def dot(a, b, n):
    return sum(a[i] * b[i] for i in range(n))


def alu(op, src, shader, control):
    a, b, c = (*src, *((NAN,) * (3 - len(src))))
    x, y, z, w = a
    if op in (Op.MOV, Op.MOVA):
        return a
    if op == Op.CRS:
        u, v, t, _ = b
        return y*t-z*v, z*u-x*t, x*v-y*u, math.nan
    if op == Op.NRM:
        square = dot(a, a, 3)
        scale = FLOAT_MAX if not square else 1/math.sqrt(square)
        return tuple(u * scale for u in a)
    if op == Op.DST:
        return 1., y*b[1], z, b[3]
    if op == Op.EXPP and shader.major == 1:
        integer = math.floor(x)
        return power(2, integer), x-integer, power(2, x), 1.
    if op == Op.LOGP and shader.major == 1:
        if not x:
            return -math.inf, 1., -math.inf, 1.
        mantissa, exponent = math.frexp(abs(x))
        return exponent-1., mantissa*2., math.log2(abs(x)), 1.
    if op == Op.SINCOS:
        return math.cos(x), math.sin(x), math.nan, math.nan
    if op == Op.LIT:
        return 1., max(0., x), power(y, max(-128., min(128., w))) if min(x, y) > 0 else 0., 1.
    scalars = {
        Op.RCP: lambda: divide(1., x),
        Op.RSQ: lambda: divide(1., math.sqrt(abs(x))),
        Op.DP3: lambda: dot(a, b, 3),
        Op.DP4: lambda: dot(a, b, 4),
        Op.DP2ADD: lambda: dot(a, b, 2) + c[0],
        Op.POW: lambda: power(abs(x), b[0]),
        Op.EXP: lambda: power(2., x),
        Op.EXPP: lambda: power(2., x),
        Op.LOG: lambda: math.log2(abs(x)) if x else -math.inf,
        Op.LOGP: lambda: math.log2(abs(x)) if x else -math.inf,
    }
    if op in scalars:
        return (scalars[op](),) * 4
    vector = {
        Op.ADD: lambda u, v, t: u + v,
        Op.SUB: lambda u, v, t: u - v,
        Op.MAD: lambda u, v, t: u * v + t,
        Op.MUL: lambda u, v, t: u * v,
        Op.MIN: lambda u, v, t: min(u, v),
        Op.MAX: lambda u, v, t: max(u, v),
        Op.SLT: lambda u, v, t: float(u < v),
        Op.SGE: lambda u, v, t: float(u >= v),
        Op.SETP: lambda u, v, t: compare(control, u, v),
        Op.LRP: lambda u, v, t: u * v + (1-u) * t,
        Op.FRC: lambda u, v, t: u - math.floor(u),
        Op.SGN: lambda u, v, t: float(u > 0) - float(u < 0),
        Op.ABS: lambda u, v, t: abs(u),
        Op.CMP: lambda u, v, t: v if u >= 0 else t,
        Op.CND: lambda u, v, t: v if u > .5 else t,
    }
    if op == Op.CND and shader.minor < 4:
        a = (a[3],) * 4
    return tuple(vector[op](*components) for components in zip(a, b, c))


def control_targets(instructions):
    """IF・ループの対応とラベル位置を一度だけ求める。"""
    exits, backs, labels, blocks = {}, {}, {}, []
    for pc, inst in enumerate(instructions):
        op = inst.op
        if op in (Op.IF, Op.IFC, Op.LOOP, Op.REP):
            blocks.append((op, pc))
        elif op == Op.ELSE:
            previous, start = blocks.pop()
            if previous not in (Op.IF, Op.IFC):
                raise ValueError("ELSE の対応がない")
            exits[start] = pc + 1
            blocks.append((op, pc))
        elif op in (Op.ENDIF, Op.ENDLOOP, Op.ENDREP):
            previous, start = blocks.pop()
            expected = {Op.ENDIF: (Op.IF, Op.IFC, Op.ELSE), Op.ENDLOOP: (Op.LOOP,),
                        Op.ENDREP: (Op.REP,)}[op]
            if previous not in expected:
                raise ValueError("ブロックの終わりが一致しない")
            exits[start], backs[pc] = pc + 1, start
        elif op == Op.LABEL:
            labels[inst.src[0].index] = pc + 1
    if blocks:
        raise ValueError("閉じていないブロック")
    return exits, backs, labels


@dataclass
class Iteration:
    first: int
    remaining: int
    index: int
    step: int
    outer_address: tuple | None


def execute(shader, constants=(), inputs=(), *, texcoords=(), constant_limit=None, partial="full",
            address="nearest", coissue_order="snapshot", budget=4096):
    """1 頂点または 1 フラグメントを実行し、書き出したレジスターを返す。"""
    if constant_limit is None:
        constant_limit = ((8 if shader.major == 1 else 32 if shader.major == 2 else 224)
                          if shader.pixel else (96 if shader.major == 1 else 256))
    regs = {(Reg.C, i): tuple(map(f32, v)) for i, v in enumerate(constants)}
    regs.update({(Reg.V, i): tuple(map(f32, v)) for i, v in enumerate(inputs)})
    coords = tuple(tuple(map(f32, v)) for v in texcoords)
    instructions = shader.instructions
    exits, backs, labels = control_targets(instructions)
    loops, calls = [], []

    def key(operand):
        index = operand.index
        if operand.relative is not None:
            index += int(read(operand.relative)[0])
        return operand.file, index

    def read(operand):
        file, index = key(operand)
        if file == Reg.C and not 0 <= index < constant_limit:
            return ZERO
        value = regs.get((file, index), ZERO if file in (Reg.C, Reg.B, Reg.I) else NAN)
        if shader.pixel and shader.major == 1:
            if file == Reg.V:
                value = tuple(saturate(x) for x in value)
            if file == Reg.C:
                value = tuple(max(-1., min(1., x)) for x in value)
            if file == Reg.A and shader.minor == 4:
                value = coords[index]
        if operand.modifier in (9, 10):
            projected = modify_source(operand, value)
            return tuple(projected[i] for i in operand.swizzle)
        return modify_source(operand, tuple(value[i] for i in operand.swizzle))

    def result(inst):
        dst, op = inst.dst, inst.op
        src = tuple(read(s) for s in inst.src)
        if op == Op.TEXCOORD:
            if shader.minor == 4:
                value = src[0][:3] + (math.nan,)
            else:
                # Windows の D3D9 では頂点が書いた w も [0, 1] に収める。
                value = tuple(saturate(x) for x in coords[dst.index])
        elif op in MATRIX:
            n, rows = MATRIX[op]
            a, b = inst.src
            value = tuple(dot(src[0], read(replace(b, index=b.index+i)), n)
                          for i in range(rows)) + NAN[rows:]
        else:
            value = alu(op, src, shader, inst.control)
        dest_key = key(dst)
        if dst.file == Reg.A and not shader.pixel:
            rounding = math.floor if address == "floor" else round
            value = tuple(rounding(v) if math.isfinite(v) else v for v in value)
        elif dst.file != Reg.P:
            scaled = (math.ldexp(x, dst.shift) for x in value)
            clamped = (saturate(x) for x in scaled) if dst.modifier & SAT else scaled
            convert = fp16 if dst.modifier & PP and partial == "half" else f32
            value = tuple(convert(x) for x in clamped)
        enabled = read(inst.predicate) if inst.predicate is not None else (True,) * 4
        return dest_key, tuple(x if (dst.mask & (1 << i) and enabled[i]) else None
                               for i, x in enumerate(value))

    def store(write):
        dest_key, value = write
        old = regs.get(dest_key, NAN)
        regs[dest_key] = tuple(before if after is None else after
                              for before, after in zip(old, value))

    def restore_loop():
        loop = loops.pop()
        if instructions[loop.first].op == Op.REP:
            return
        saved = loop.outer_address
        if saved is None:
            regs.pop((Reg.AL, 0), None)
        elif not calls or any(instructions[parent.first].op == Op.LOOP
                              for parent in loops[calls[-1][1]:]):
            regs[Reg.AL, 0] = saved
        # 呼び出し先の最外 LOOP は、最後に実行した番地を呼び出し元へ渡す。

    for inst in instructions:
        if inst.op == Op.DEF:
            value = tuple(map(word_float, inst.literal))
        elif inst.op == Op.DEFI:
            value = tuple(x if x < 2**31 else x - 2**32 for x in inst.literal)
        elif inst.op == Op.DEFB:
            value = (bool(inst.literal[0]),) * 4
        else:
            continue
        regs[key(inst.dst)] = value

    pc = 0
    while pc < len(instructions):
        budget -= 1
        if budget < 0:
            raise ValueError("解釈の命令数が上限に達した")
        inst = instructions[pc]
        op = inst.op
        if op in (*IMMEDIATES, Op.NOP, Op.DCL, Op.LABEL, Op.ENDIF):
            pass
        elif op == Op.PHASE:
            for dest_key, value in regs.items():
                if dest_key[0] == Reg.R:
                    regs[dest_key] = value[:3] + (math.nan,)
        elif op in (Op.IF, Op.IFC):
            a = read(inst.src[0])[0]
            taken = a if op == Op.IF else compare(inst.control, a, read(inst.src[1])[0])
            if not taken:
                pc = exits[pc]
                continue
        elif op == Op.ELSE:
            pc = exits[pc]
            continue
        elif op in (Op.LOOP, Op.REP):
            count, start, step, _ = read(inst.src[-1])
            if count <= 0:
                pc = exits[pc]
                continue
            saved = regs.get((Reg.AL, 0))
            loops.append(Iteration(pc, count, start, step, saved))
            if op == Op.LOOP:
                regs[Reg.AL, 0] = (start,) * 4
        elif op in (Op.ENDLOOP, Op.ENDREP):
            loop = loops[-1]
            if loop.first != backs[pc]:
                raise ValueError("ループの対応が一致しない")
            if loop.remaining > 1:
                loop.remaining -= 1
                if op == Op.ENDLOOP:
                    loop.index += loop.step
                    regs[Reg.AL, 0] = (loop.index,) * 4
                pc = loop.first + 1
                continue
            restore_loop()
        elif op in (Op.BREAK, Op.BREAKC, Op.BREAKP):
            if (op == Op.BREAK or (op == Op.BREAKP and read(inst.src[0])[0])
                    or (op == Op.BREAKC and compare(inst.control, *(read(s)[0] for s in inst.src)))):
                pc = exits[loops[-1].first]
                restore_loop()
                continue
        elif op in (Op.CALL, Op.CALLNZ):
            if op == Op.CALL or read(inst.src[1])[0]:
                calls.append((pc + 1, len(loops)))
                pc = labels[inst.src[0].index]
                continue
        elif op == Op.RET:
            if not calls:
                break
            pc, depth = calls.pop()
            while len(loops) > depth:
                restore_loop()
            continue
        elif pc+1 < len(instructions) and instructions[pc+1].coissue:
            first = result(inst)
            if coissue_order == "serial":
                store(first)
                store(result(instructions[pc+1]))
            else:
                second = result(instructions[pc+1])
                store(first)
                store(second)
            budget -= 1
            pc += 1
        else:
            if inst.coissue:
                raise ValueError("共発行する先行命令がない")
            store(result(inst))
        pc += 1
    return regs
