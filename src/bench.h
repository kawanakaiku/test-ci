/* swraster: CPU で描く描き手 (WARP・lavapipe・SwiftShader・llvmpipe) を同じ負荷で比べる。
 * 負荷は th15heat の cpu-vulkan.c (全面の写しの鎖) と th15root の gles-frame.c の道中の 3 負荷
 * (描き先の順 0→1→2→1→2→0、最後に 1280×700 へ上下反転で写す) を、API に依らない命令の列にしたもの。
 * 座標は D3D の決まり (NDC の y は上向き、ビューポートと矩形は左上が原点、uv の v=0 はテクスチャーの 0 行目)。
 * Vulkan・GL の裏方は y を反転して、読み戻した画素が D3D と同じ並びになるようにする。 */
#ifndef SWBENCH_H
#define SWBENCH_H
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>

enum { W = 1280, H = 960, OUT_H = 700, TEX = 128, MAX_TARGETS = 4, MAX_OPS = 512 };

enum op_kind { OP_BEGIN, OP_VIEWPORT, OP_CLEAR, OP_DRAW, OP_END };
/* 描画の状態。depth が無い描き先には NODEPTH だけを使う。 */
enum draw_state { ST_DEPTH_WRITE, ST_DEPTH_TEST, ST_DEPTH_TEST_BLEND, ST_NODEPTH, ST_COUNT };
/* 描画の元: 0 は素材のテクスチャー、1 以上は描き先 (src-1)。 */
enum { SRC_SPRITE = 0 };

struct op {
    int kind;
    int target;            /* OP_BEGIN */
    int rect[4];           /* OP_VIEWPORT・OP_CLEAR (x, y, w, h。w=0 は全面) */
    int clear_color, clear_depth;
    float color[4];
    int src, state, flip;  /* OP_DRAW */
    float pos[4];          /* NDC の x, y, w, h */
    float tint[4], uvoff[2];
};

struct target_desc { int w, h, depth; };

struct workload {
    char name[32];
    int ntargets;
    struct target_desc targets[MAX_TARGETS];
    int readback;          /* 読み戻す描き先 */
    int nops, ninit;
    struct op ops[MAX_OPS];   /* 1 枚分 */
    struct op init[16];       /* 最初に 1 回 */
    double draw_pixels, clear_pixels; /* 1 枚あたり */
    int draws, passes;
};

extern struct workload wl;
extern uint32_t sprite_pixels[TEX * TEX]; /* RGBA8 (R が下位バイト) */

struct result {
    char api[16], driver[160], note[200];
};

/* 裏方: 用意・1 枚・待ち・読み戻し・片付け。frame は待たない (同期は finish)。 */
struct backend {
    const char *name;
    int (*init)(const char *dll, struct result *r);
    void (*frame)(void);
    void (*finish)(void);
    int (*readback)(uint8_t *rgba); /* 描き先 wl.readback を RGBA8 で上の行から */
    void (*shutdown)(void);
};

void build_workload(const char *name);
void trace(const char *stage);
void fail(const char *fmt, ...);
double now_ms(void);
const char *getenv_or(const char *name, const char *fallback);
HMODULE load_dll(const char *path);
HWND hidden_window(int w, int h);

extern const struct backend backend_vk, backend_d3d11, backend_d3d12, backend_d3d9, backend_gl;
#endif
