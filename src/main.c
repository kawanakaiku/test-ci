/* swraster の本体: 引数・核の制限・負荷の命令の列・計測・読み戻し。 */
#include "bench.h"
#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <tlhelp32.h>
#include <timeapi.h>

struct workload wl;
uint32_t sprite_pixels[TEX * TEX];
static struct op *cur;

/* SWB_TRACE があれば段ごとに時刻を出す (止まる所を探す)。 */
void trace(const char *stage)
{
    static LARGE_INTEGER f, t0;
    LARGE_INTEGER t;
    if (!getenv("SWB_TRACE")) return;
    if (!f.QuadPart) { QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0); }
    QueryPerformanceCounter(&t);
    printf("NOTE trace %.1fms %s\n", (t.QuadPart - t0.QuadPart) * 1000.0 / f.QuadPart, stage);
}

void fail(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("FAIL ", stdout);
    vfprintf(stdout, fmt, ap);
    fputc('\n', stdout);
    va_end(ap);
    fflush(stdout);
    ExitProcess(3);
}

double now_ms(void)
{
    static LARGE_INTEGER freq;
    LARGE_INTEGER t;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t);
    return t.QuadPart * 1000.0 / freq.QuadPart;
}

const char *getenv_or(const char *name, const char *fallback)
{
    const char *v = getenv(name);
    return v && *v ? v : fallback;
}

HMODULE load_dll(const char *path)
{
    HMODULE m = strchr(path, '\\') || strchr(path, '/')
        ? LoadLibraryExA(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH) : LoadLibraryA(path);
    if (!m) fail("LoadLibrary %s: %lu", path, GetLastError());
    return m;
}

HWND hidden_window(int w, int h)
{
    WNDCLASSA wc = {0};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "swbench";
    RegisterClassA(&wc);
    HWND hwnd = CreateWindowA("swbench", "swbench", WS_OVERLAPPEDWINDOW, 0, 0, w, h, NULL, NULL, wc.hInstance, NULL);
    if (!hwnd) fail("CreateWindow %lu", GetLastError());
    return hwnd;
}

/* ---- 負荷 ---- */

static int vp[4];
static int cur_target;

static struct op *emit(int kind)
{
    if (wl.nops >= MAX_OPS) fail("too many ops");
    struct op *o = &wl.ops[wl.nops++];
    memset(o, 0, sizeof(*o));
    o->kind = kind;
    return o;
}

static void begin(int t)
{
    emit(OP_BEGIN)->target = t;
    cur_target = t;
}

static void viewport(int x, int y, int w, int h)
{
    struct op *o = emit(OP_VIEWPORT);
    o->rect[0] = x; o->rect[1] = y; o->rect[2] = w; o->rect[3] = h;
    vp[0] = x; vp[1] = y; vp[2] = w; vp[3] = h;
}

static void clear(const int *rect, int color, int depth, float r, float g, float b, float a)
{
    struct op *o = emit(OP_CLEAR);
    const struct target_desc *t = &wl.targets[cur_target];
    if (rect) memcpy(o->rect, rect, sizeof(o->rect));
    o->clear_color = color;
    o->clear_depth = depth;
    o->color[0] = r; o->color[1] = g; o->color[2] = b; o->color[3] = a;
    wl.clear_pixels += rect ? (double)rect[2] * rect[3] : (double)t->w * t->h;
}

/* 矩形を描き先の画素に写した面積 (ビューポートと描き先で切る)。 */
static double covered(const float *p)
{
    const struct target_desc *t = &wl.targets[cur_target];
    double x0 = vp[0] + (p[0] + 1) * 0.5 * vp[2], x1 = vp[0] + (p[0] + p[2] + 1) * 0.5 * vp[2];
    double y0 = vp[1] + (1 - (p[1] + p[3])) * 0.5 * vp[3], y1 = vp[1] + (1 - p[1]) * 0.5 * vp[3];
    double cx0 = vp[0] > 0 ? vp[0] : 0, cy0 = vp[1] > 0 ? vp[1] : 0;
    double cx1 = vp[0] + vp[2] < t->w ? vp[0] + vp[2] : t->w, cy1 = vp[1] + vp[3] < t->h ? vp[1] + vp[3] : t->h;
    x0 = x0 > cx0 ? x0 : cx0; y0 = y0 > cy0 ? y0 : cy0;
    x1 = x1 < cx1 ? x1 : cx1; y1 = y1 < cy1 ? y1 : cy1;
    return x1 > x0 && y1 > y0 ? (x1 - x0) * (y1 - y0) : 0;
}

static struct op *draw(int src, float x, float y, float w, float h, int state, int flip)
{
    struct op *o = emit(OP_DRAW);
    o->src = src;
    o->pos[0] = x; o->pos[1] = y; o->pos[2] = w; o->pos[3] = h;
    o->state = state;
    o->flip = flip;
    o->tint[0] = o->tint[1] = o->tint[2] = o->tint[3] = 1;
    wl.draw_pixels += covered(o->pos);
    wl.draws++;
    return o;
}

static void end(void)
{
    emit(OP_END);
    wl.passes++;
}

/* gles-frame.c の stage_pass_draw() と pass() (flags=0) を写したもの。
 * GL の描き先 fb[0..2] は、ここでは描き先 0..2。描画の元の color[i] は src = i+1。 */
static const int stage_draws[] = {0, 4, 2, 4, 9, 28, 1};
static void stage_pass_draw(int scene, int n, int input)
{
    const int narrow = n < 4;
    const unsigned sprites = scene == 1 ? 1 : scene == 2 ? 3 : 6;
    const int draws = stage_draws[n];
    if (n == 1) {
        draw(SRC_SPRITE, -1, -1, 2, 2, ST_DEPTH_WRITE, 0);
        draw(SRC_SPRITE, -.6f, -.7f, 1.2f, 1.4f, ST_DEPTH_WRITE, 0);
    } else {
        if (n == 4) viewport(0, 0, W, H);
        draw(input, -1, -1, 2, 2, ST_DEPTH_TEST, 0);
        if (n == 4) viewport(256, 32, 768, 896);
    }
    for (int i = n == 1 ? 2 : 1; i < draws; ++i) {
        unsigned copies = n > 1 && n != 3 && i > 3 ? sprites : 1;
        for (unsigned j = 0; j < copies; ++j) {
            float x = -.94f + ((i * 23 + j * 31) % 89) * .020f;
            float y = -.96f + ((i * 37 + j * 19) % 89) * .020f;
            draw(SRC_SPRITE, x, y, narrow ? .12f : .085f, narrow ? .15f : .105f, ST_DEPTH_TEST_BLEND, 0);
        }
    }
}

static void stage_pass(int scene, int n)
{
    static const int target[] = {0, 1, 2, 1, 2, 0};
    static const int narrow_rect[4] = {436, 244, 408, 472}, wide_rect[4] = {256, 32, 768, 896};
    if (n == 6) {
        begin(3);
        viewport(0, 0, W, OUT_H);
        draw(1 + 0, -1, -1, 2, 2, ST_NODEPTH, 1);
        end();
        return;
    }
    begin(target[n]);
    viewport(0, 0, W, H);
    const int *rect = n == 0 || n == 5 ? NULL : n == 4 ? wide_rect : narrow_rect;
    int color = n == 0 || n == 1 || n == 5;
    clear(rect, color, 1, n == 0 ? 1.0f : 0.12f, 0.1f, 0.16f, 1.0f);
    if (n == 1) {
        clear(rect, color, 1, 0.12f, 0.1f, 0.16f, 1.0f);
        viewport(436, 244, 408, 472);
    } else if (n == 2 || n == 3) {
        viewport(436, 244, 408, 472);
    }
    if (n >= 1) stage_pass_draw(scene, n, n == 3 ? 1 + 2 : n == 5 ? 1 + 2 : 1 + 1);
    end();
}

void build_workload(const char *name)
{
    memset(&wl, 0, sizeof(wl));
    snprintf(wl.name, sizeof(wl.name), "%s", name);
    for (unsigned i = 0; i < TEX * TEX; i++)
        sprite_pixels[i] = 0xd0000000u | (i * 3257u & 0xffffffu);
    if (!strncmp(name, "chain", 5)) {
        /* cpu-vulkan.c: 2 枚を交互に、全面の写しを passes 回。深度・ブレンドなし。 */
        int passes = atoi(name + 5);
        if (passes < 1 || passes > 10) fail("bad workload %s", name);
        wl.ntargets = 2;
        for (int i = 0; i < 2; i++) wl.targets[i] = (struct target_desc){W, H, 0};
        for (int i = 0; i < passes; i++) {
            begin(i % 2);
            viewport(0, 0, W, H);
            struct op *o = draw(1 + (i + 1) % 2, -1, -1, 2, 2, ST_NODEPTH, 0);
            o->tint[0] = 0.98f; o->tint[1] = 0.96f; o->tint[2] = 0.94f; o->tint[3] = 0.8f;
            o->uvoff[0] = 0.00033f; o->uvoff[1] = 0.00051f;
            end();
        }
        wl.readback = (passes - 1) % 2;
    } else if (!strncmp(name, "scene", 5)) {
        int scene = atoi(name + 5);
        if (scene < 1 || scene > 3) fail("bad workload %s", name);
        wl.ntargets = 4;
        for (int i = 0; i < 3; i++) wl.targets[i] = (struct target_desc){W, H, 1};
        wl.targets[3] = (struct target_desc){W, OUT_H, 0};
        for (int n = 0; n < 7; n++) stage_pass(scene, n);
        wl.readback = 3;
    } else {
        fail("bad workload %s", name);
    }
    /* 最初の色 (gles-frame の作りのときの Clear に合わせる)。 */
    for (int i = 0; i < wl.ntargets; i++) {
        struct op *o = &wl.init[wl.ninit++];
        memset(o, 0, sizeof(*o));
        o->kind = OP_CLEAR;
        o->target = i;
        o->clear_color = 1;
        o->clear_depth = wl.targets[i].depth;
        o->color[0] = 0.13f * (i + 1); o->color[1] = 0.21f * (i + 1); o->color[2] = 0.15f * (i + 1); o->color[3] = 1;
    }
    (void)cur;
}

/* ---- 核の制限と CPU の情報 ---- */

static int ncores, nlogical;
static DWORD_PTR order[64]; /* 核ごとに 1 つ目の論理 CPU を先に並べる */

static void topology(void)
{
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, NULL, &len);
    BYTE *buf = malloc(len);
    if (!buf || !GetLogicalProcessorInformationEx(RelationProcessorCore, (void *)buf, &len)) fail("topology");
    DWORD_PTR masks[64];
    for (DWORD off = 0; off < len;) {
        SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *p = (void *)(buf + off);
        if (ncores < 64) masks[ncores++] = p->Processor.GroupMask[0].Mask;
        off += p->Size;
    }
    for (int round = 0; round < 64; round++)
        for (int c = 0; c < ncores; c++) {
            int seen = 0;
            for (int b = 0; b < 64; b++)
                if (masks[c] >> b & 1) {
                    if (seen++ == round && nlogical < 64) order[nlogical++] = (DWORD_PTR)1 << b;
                }
        }
    free(buf);
}

static void cpu_name(char *out, size_t size, DWORD *mhz)
{
    HKEY key;
    DWORD len = (DWORD)size, len2 = sizeof(*mhz);
    out[0] = 0;
    *mhz = 0;
    if (!RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", 0, KEY_READ, &key)) {
        RegQueryValueExA(key, "ProcessorNameString", NULL, NULL, (BYTE *)out, &len);
        RegQueryValueExA(key, "~MHz", NULL, NULL, (BYTE *)mhz, &len2);
        RegCloseKey(key);
    }
    for (char *c = out; *c; c++) if (*c == ' ' && c[1] == ' ') memmove(c, c + 1, strlen(c));
}

/* affinity: 0 = job object + プロセス、1 = プロセスだけ、2 = 縛らない (数だけ記録) */
static int affinity_mode;

static DWORD_PTR limit_cpus(int n)
{
    DWORD_PTR mask = 0;
    if (n <= 0 || n > nlogical) n = nlogical;
    for (int i = 0; i < n; i++) mask |= order[i];
    if (affinity_mode == 2) return mask;
    HANDLE job = affinity_mode == 0 ? CreateJobObjectA(NULL, NULL) : NULL;
    JOBOBJECT_BASIC_LIMIT_INFORMATION info = {0};
    info.LimitFlags = JOB_OBJECT_LIMIT_AFFINITY;
    info.Affinity = mask;
    if (affinity_mode == 0 && (!job || !SetInformationJobObject(job, JobObjectBasicLimitInformation, &info, sizeof(info))
            || !AssignProcessToJobObject(job, GetCurrentProcess())))
        printf("NOTE job object affinity failed: %lu\n", GetLastError());
    if (!SetProcessAffinityMask(GetCurrentProcess(), mask))
        printf("NOTE SetProcessAffinityMask failed: %lu\n", GetLastError());
    DWORD_PTR proc = 0, sys = 0;
    GetProcessAffinityMask(GetCurrentProcess(), &proc, &sys);
    return proc;
}

/* ---- スレッドごとの CPU 時間 ---- */

struct thread_time { DWORD id; double ms; };

static int thread_times(struct thread_time *out, int max)
{
    int n = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te = {sizeof(te)};
    if (snap == INVALID_HANDLE_VALUE) return 0;
    for (BOOL ok = Thread32First(snap, &te); ok && n < max; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != GetCurrentProcessId()) continue;
        HANDLE t = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, te.th32ThreadID);
        FILETIME c, e, k, u;
        if (t && GetThreadTimes(t, &c, &e, &k, &u)) {
            ULARGE_INTEGER kk = {{k.dwLowDateTime, k.dwHighDateTime}}, uu = {{u.dwLowDateTime, u.dwHighDateTime}};
            out[n].id = te.th32ThreadID;
            out[n].ms = (kk.QuadPart + uu.QuadPart) / 10000.0;
            n++;
        }
        if (t) CloseHandle(t);
        te.dwSize = sizeof(te);
    }
    CloseHandle(snap);
    return n;
}

static double process_ms(void)
{
    FILETIME c, e, k, u;
    GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u);
    ULARGE_INTEGER kk = {{k.dwLowDateTime, k.dwHighDateTime}}, uu = {{u.dwLowDateTime, u.dwHighDateTime}};
    return (kk.QuadPart + uu.QuadPart) / 10000.0;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

int main(int argc, char **argv)
{
    const char *api = argc > 1 ? argv[1] : "", *dll = "", *scene = "scene1", *dump = NULL, *label = "";
    int cpus = 0, warmup = 3, max_frames = 300, min_frames = 5, timer = 1;
    double seconds = 3.0;
    setvbuf(stdout, NULL, _IONBF, 0);
    for (int i = 2; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "--dll")) dll = argv[i + 1];
        else if (!strcmp(argv[i], "--scene")) scene = argv[i + 1];
        else if (!strcmp(argv[i], "--cpus")) cpus = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--seconds")) seconds = atof(argv[i + 1]);
        else if (!strcmp(argv[i], "--frames")) max_frames = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--warmup")) warmup = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--timer")) timer = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--affinity"))
            affinity_mode = !strcmp(argv[i + 1], "proc") ? 1 : !strcmp(argv[i + 1], "none") ? 2 : 0;
        else if (!strcmp(argv[i], "--dump")) dump = argv[i + 1];
        else if (!strcmp(argv[i], "--label")) label = argv[i + 1];
        else fail("unknown option %s", argv[i]);
    }
    const struct backend *bk =
        !strcmp(api, "vk") ? &backend_vk : !strcmp(api, "d3d11") ? &backend_d3d11 :
        !strcmp(api, "d3d12") ? &backend_d3d12 : !strcmp(api, "d3d9") ? &backend_d3d9 :
        !strcmp(api, "gl") ? &backend_gl : NULL;
    if (!bk) fail("usage: swbench vk|d3d11|d3d12|d3d9|gl [--dll x] [--scene chain3|chain5|scene1..3] [--cpus n] [--seconds s] [--dump f]");

    /* WARP の D3D11・D3D9 は待ちが Windows の時計の刻み (既定 15.6 ms) に揃う。既定で 1 ms にする (--timer 0 で外す)。 */
    if (timer > 0) timeBeginPeriod(timer);
    topology();
    char cpu[128];
    DWORD mhz;
    cpu_name(cpu, sizeof(cpu), &mhz);
    DWORD_PTR mask = limit_cpus(cpus);
    int used = 0;
    for (int b = 0; b < 64; b++) used += (int)(mask >> b & 1);
    build_workload(scene);

    struct result r = {{0}};
    snprintf(r.api, sizeof(r.api), "%s", api);
    double t0 = now_ms();
    trace("init-start");
    if (!bk->init(dll, &r)) fail("init %s", api);
    trace("init-done");
    for (int i = 0; i < warmup; i++) { bk->frame(); trace("warm-submitted"); bk->finish(); trace("warm-finished"); }
    double init_ms = now_ms() - t0;

    static double frame_ms[1000];
    static struct thread_time before[256], after[256];
    if (max_frames > 1000) max_frames = 1000;
    int nb = thread_times(before, 256);
    double cpu0 = process_ms(), start = now_ms();
    int frames = 0;
    while (frames < max_frames) {
        double f0 = now_ms();
        bk->frame();
        bk->finish();
        frame_ms[frames++] = now_ms() - f0;
        if (frames >= min_frames && now_ms() - start >= seconds * 1000) break;
    }
    double wall = now_ms() - start, cpu_ms = process_ms() - cpu0;
    int na = thread_times(after, 256);
    trace("measured");

    /* 計測の間に 5% 以上 CPU を使ったスレッドの数と、最も使ったスレッドの割合。 */
    int active = 0;
    double top = 0;
    for (int i = 0; i < na; i++) {
        double d = after[i].ms;
        for (int j = 0; j < nb; j++) if (before[j].id == after[i].id) { d -= before[j].ms; break; }
        if (d > wall * 0.05) active++;
        if (d > top) top = d;
    }

    const struct target_desc *t = &wl.targets[wl.readback];
    size_t len = (size_t)t->w * t->h * 4;
    uint8_t *rgba = malloc(len);
    if (!rgba || !bk->readback(rgba)) fail("readback");
    trace("readback-done");
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < len; i++) hash = (hash ^ rgba[i]) * 16777619u;
    if (dump) {
        FILE *f = fopen(dump, "wb");
        if (!f || fwrite(rgba, 1, len, f) != len) fail("dump %s", dump);
        fclose(f);
    }
    qsort(frame_ms, frames, sizeof(double), cmp_double);
    double med = frames & 1 ? frame_ms[frames / 2] : (frame_ms[frames / 2 - 1] + frame_ms[frames / 2]) / 2;
    double mean = wall / frames;
    printf("RESULT label=%s api=%s scene=%s cpus=%d mask=%#llx frames=%d ms_med=%.3f ms_mean=%.3f ms_min=%.3f"
           " cpu_ms_per_frame=%.3f cores_used=%.2f draw_mpix_per_frame=%.4f clear_mpix_per_frame=%.4f"
           " mpix_s=%.2f mpix_s_med=%.2f threads_active=%d top_thread=%.2f passes=%d draws=%d init_ms=%.0f"
           " hash=%08x size=%dx%d logical=%d cores=%d cpu_mhz=%lu timer=%d affinity=%s\n",
           label, api, scene, used, (unsigned long long)mask, frames, med, mean, frame_ms[0],
           cpu_ms / frames, cpu_ms / wall, wl.draw_pixels / 1e6, wl.clear_pixels / 1e6,
           wl.draw_pixels * frames / (wall * 1000), wl.draw_pixels / (med * 1000),
           active, top / wall, wl.passes, wl.draws, init_ms, hash, t->w, t->h, nlogical, ncores, mhz, timer, affinity_mode == 0 ? "job" : affinity_mode == 1 ? "proc" : "none");
    printf("DRIVER label=%s api=%s driver=%s note=%s cpu=%s\n", label, api, r.driver, r.note, cpu);
    /* 実際に読み込まれた描き手の DLL の場所。 */
    static const char *mods[] = {"vulkan-1.dll", "vulkan_lvp.dll", "vk_swiftshader.dll", "d3d10warp.dll", "d3d9on12.dll",
                                 "d3d12core.dll", "d3d11.dll", "d3d9.dll", "opengl32.dll", "libgallium_wgl.dll", "libLLVM-23.dll"};
    printf("MODULES label=%s", label);
    for (size_t i = 0; i < sizeof(mods) / sizeof(*mods); i++) {
        HMODULE m = GetModuleHandleA(mods[i]);
        char path[MAX_PATH];
        if (m && GetModuleFileNameA(m, path, sizeof(path))) {
            for (char *c = path; *c; c++) if (*c == ' ') *c = '_';
            printf(" %s", path);
        }
    }
    putchar('\n');
    bk->shutdown();
    free(rgba);
    fflush(stdout);
    /* 描き手の DLL の片付けで止まることがあるので、ここで抜ける。 */
    ExitProcess(0);
}
