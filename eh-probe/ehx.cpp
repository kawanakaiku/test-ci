/* C++ の例外の「入れ子」の形を集めた試験。1 行ずつ「名前 = 値」を出し、期待の値と違えば NG を付ける。
 * clang (x86・x64・ARM64・ARM64EC) と MSVC で組める。clang の組みには SDK のヘッダーが要らない。
 * 引数の番号を付けると、その 1 つだけを流す (落ちる形を数えるため)。100 以上は terminate で終わる形で、番号を付けたときだけ流す。
 * 期待の値は C++ の規格から決まる物だけを書く。Windows に聞く物は want を ANY にして、出力の全行を比べる */
#define NOINLINE __declspec(noinline)
#if defined(_MSC_VER) && !defined(__clang__)
#define EHX_MSVC
#include <windows.h>
#include <eh.h>
#include <exception>
#include <malloc.h>
#include <setjmp.h>
using EP = EXCEPTION_POINTERS;
#else
#ifdef _WIN64
typedef unsigned __int64 size_t; typedef unsigned __int64 uptr;
#else
typedef unsigned int size_t; typedef unsigned int uptr;
#endif
typedef unsigned long DWORD;
struct ER { DWORD ExceptionCode, ExceptionFlags; ER *Next; void *Address; DWORD NumberParameters; uptr Info[15]; };
struct EP { ER *ExceptionRecord; void *ContextRecord; };
extern "C" {
__declspec(dllimport) void __stdcall RaiseException(DWORD, DWORD, DWORD, const uptr *);
__declspec(dllimport) void *__stdcall CreateThread(void *, size_t, DWORD (__stdcall *)(void *), void *, DWORD, DWORD *);
__declspec(dllimport) DWORD __stdcall WaitForSingleObject(void *, DWORD);
__declspec(dllimport) int __stdcall CloseHandle(void *);
__declspec(dllimport) void __stdcall ExitProcess(unsigned int);
__declspec(dllimport) void *__stdcall GetStdHandle(DWORD);
__declspec(dllimport) char *__stdcall GetCommandLineA(void);
__declspec(dllimport) int __stdcall WriteFile(void *, const void *, DWORD, DWORD *, void *);
unsigned long __cdecl _exception_code(void); void *__cdecl _exception_info(void); int __cdecl _abnormal_termination(void);
void *__cdecl _alloca(size_t);
__declspec(dllimport) int __cdecl __uncaught_exceptions(void);
typedef void (__cdecl *se_func)(unsigned int, EP *);
__declspec(dllimport) se_func __cdecl _set_se_translator(se_func);
typedef void (__cdecl *term_func)(void);
__declspec(dllimport) term_func __cdecl set_terminate(term_func);
__declspec(dllimport) void __cdecl terminate(void);
typedef long (__stdcall *top_filter)(EP *);
__declspec(dllimport) top_filter __stdcall SetUnhandledExceptionFilter(top_filter);
}
/* msvcp140 の exception_ptr の中身 (<exception> が使う関数) */
__declspec(dllimport) void __cdecl __ExceptionPtrCreate(void *);
__declspec(dllimport) void __cdecl __ExceptionPtrDestroy(void *);
__declspec(dllimport) void __cdecl __ExceptionPtrCurrentException(void *);
__declspec(dllimport) void __cdecl __ExceptionPtrRethrow(const void *);
#endif
#ifdef EHX_MSVC
static int uncaught_count() { return std::uncaught_exceptions(); }
#else
static int uncaught_count() { return __uncaught_exceptions(); }
#endif
#define ANY (-0x7fffffff)

static int failures, only, cur;
#define T(name, expr, want) do { if (++cur == only || !only) show(name, expr, want); } while (0)
static void out(const char *s) { DWORD n = 0, w; while (s[n]) n++; WriteFile(GetStdHandle((DWORD)-11), s, n, &w, 0); }
static char *num(char *p, int v) { char t[12]; int n = 0; unsigned u = v; if (v < 0) { *p++ = '-'; u = 0u - u; } do t[n++] = (char)('0' + u % 10); while (u /= 10); while (n) *p++ = t[--n]; *p = 0; return p; }
static NOINLINE void show(const char *name, int v, int want)
{
    char b[200], *p = b; while (*name) *p++ = *name++; *p++ = ' '; *p++ = '='; *p++ = ' '; p = num(p, v);
    if (want != ANY && v != want) { failures++; *p++ = ' '; *p++ = 'N'; *p++ = 'G'; *p++ = ' '; p = num(p, want); }
    *p++ = '\r'; *p++ = '\n'; *p = 0; out(b);
}

static int live, copies, order;                 /* 残っている物・写しの数・後始末の順 */
struct Obj { int v; Obj(int x) : v(x) { live++; } Obj(const Obj &o) : v(o.v) { live++; copies++; } ~Obj() { live--; } };
struct Sub : Obj { int w; Sub(int x) : Obj(x), w(x + 1) {} };
struct Mark { int n; Mark(int k) : n(k) {} ~Mark() { order = order * 10 + n; } };
extern "C" int volatile sink; int volatile sink = 0;
static NOINLINE int thr(int n) { if (n) throw n; return sink; }
static NOINLINE int thr_obj(int n) { if (n) throw Obj(n); return sink; }
static NOINLINE int thr_sub(int n) { if (n) throw Sub(n); return sink; }
static NOINLINE void again(void) { throw; }
static NOINLINE void deep_again(int n) { Mark m(1); if (n) deep_again(n - 1); else throw; }
static NOINLINE void seh(DWORD c) { RaiseException(c, 0, 0, 0); }

/* 1. 投げ直し */
static NOINLINE int r_basic(int n) { try { try { thr(n); } catch (int e) { if (e > 5) throw; return e; } } catch (int e) { return e + 1000; } return 0; }
static NOINLINE int r_types(int n) { try { try { thr_obj(n); } catch (Obj &o) { o.v++; throw; } } catch (int) { return -1; } catch (Obj &o) { return o.v + 100; } return 0; }
static NOINLINE int r_byvalue(int n) { try { try { thr_obj(n); } catch (Obj o) { o.v++; throw; } } catch (const Obj &o) { return o.v + 100; } return 0; }
static NOINLINE int r_ellipsis(int n) { try { try { thr_sub(n); } catch (...) { throw; } } catch (Obj &o) { return o.v; } return 0; }
static NOINLINE int r_three(int n) { try { try { try { thr(n); } catch (int) { throw; } } catch (int) { throw; } } catch (int e) { return e * 3; } return 0; }
static NOINLINE int r_helper(int n) { try { try { thr(n); } catch (...) { deep_again(3); } } catch (int e) { return e + 7; } return 0; }
static NOINLINE int r_new(int n) { try { try { thr(n); } catch (int e) { throw Obj(e * 2); } } catch (int) { return -1; } catch (Obj &o) { return o.v; } return 0; }
static NOINLINE int r_new_same(int n) { try { try { thr(n); } catch (int e) { throw e + 1; } } catch (int e) { return e; } return 0; }
static NOINLINE int r_regs(int a, int b, int c, int d)
{
    int s = 0, x = a ^ b, y = b * c, z = c - d, w = d + a;
    for (int i = 0; i < 5; i++) { try { try { s += thr(i & 1 ? i : 0); } catch (int e) { if (e == 3) throw; s += e * x; } } catch (int e) { s += e * y; } x += z; y ^= w; z += i; w -= x; }
    return s + x + y + z + w;
}
static int r_regs_want(int a, int b, int c, int d) { int s = 0, x = a ^ b, y = b * c, z = c - d, w = d + a; for (int i = 0; i < 5; i++) { if (i == 1) s += i * x; if (i == 3) s += i * y; x += z; y ^= w; z += i; w -= x; } return s + x + y + z + w; }
/* catch の中に、済んだ try がある (cl はここで ESP を書き直す) */
static NOINLINE int r_inner_done(int n) { try { try { thr(n); } catch (int e) { try { thr(e + 1); } catch (int f) { sink = f; } throw; } } catch (int e) { return e * 100 + sink; } return 0; }
static NOINLINE int r_inner_new(int n) { try { try { thr(n); } catch (int e) { try { thr(e + 1); } catch (int f) { throw f + 1; } } } catch (int e) { return e; } return 0; }
static NOINLINE int r_inner_twice(int n) { int r = 0; try { try { thr(n); } catch (int e) { try { throw; } catch (int f) { r = e * 10 + f; } throw; } } catch (int e) { return r * 10 + e; } return 0; }
static NOINLINE int r_inner_out(int n) { try { try { thr(n); } catch (int) { try { thr_obj(n + 1); } catch (Obj &) { throw; } } } catch (int) { return -1; } catch (Obj &o) { return o.v; } return 0; }
static NOINLINE int r_through(int n) { try { try { thr(n); } catch (int) { try { throw; } catch (Obj &) { return -1; } } } catch (int e) { return e + 5; } return 0; }
static NOINLINE int r_out(int n) { Mark m(2); try { Mark k(3); thr(n); } catch (int) { Mark l(4); throw; } return 0; }
static NOINLINE int r_out_caller(int n) { order = 0; try { r_out(n); } catch (int e) { return order * 10 + e; } return -1; }
static NOINLINE int r_alloca(int n)
{
    char *volatile p = (char *)_alloca(n * 64 + 16); p[0] = 1; p[n * 64] = 2;
    try { char *q = (char *)_alloca(n * 128 + 16); q[0] = 3; p = q; try { thr(n); } catch (int e) { if (e > 2) throw; } } catch (int e) { return e * 10 + p[0]; }
    return -1;
}
static NOINLINE int r_many(int n) { int s = 0; for (int i = 0; i < n; i++) s += r_basic(6 + (i & 3)) - 1000 + r_inner_done(1) - 100; return s; }
static NOINLINE int r_loop(int n) { int s = 0; for (int i = 0; i < n; i++) { try { try { thr(9); } catch (int) { throw; } } catch (int e) { s += e; } } return s; } /* 1 つの関数の中でスタックが減り続けない */
static NOINLINE int r_recursive(int n) { try { try { if (n) r_recursive(n - 1); thr(1); } catch (int) { throw; } } catch (int e) { throw e + 1; } return 0; }
static NOINLINE int r_recursive_caller(int n) { try { r_recursive(n); } catch (int e) { return e; } return -1; }

/* 2. catch から出る */
static NOINLINE int j_return(int n) { for (;;) { Mark m(1); try { thr(n); } catch (int e) { Mark k(2); try { thr(e + 1); } catch (int f) { Mark l(3); return f; } } } }
static NOINLINE int j_goto(int n) { int s = 0; again_: try { try { thr(n - s); return s * 10; } catch (int e) { try { thr(e); } catch (int) { s++; goto again_; } } } catch (int) { return -1; } return -2; }
static NOINLINE int j_continue(int n) { int s = 0; for (int i = 1; i <= n; i++) { try { try { thr(i); } catch (int e) { if (e & 1) continue; if (e == 8) break; throw; } } catch (int e) { s += e; continue; } s = -1000; } return s; }
static NOINLINE int j_then_throw(int n) { int s = 0; for (int i = 0; i < 3; i++) { try { thr(n); } catch (int) { goto next; } next: try { try { thr(n + i); } catch (int) { throw; } } catch (int e) { s = s * 10 + e; } } return s; }

/* 3. 例外の物の寿命 */
static NOINLINE int o_life(void) { live = copies = 0; int r = r_types(5); r += r_byvalue(5); r += r_ellipsis(5); r += r_new(5); return live * 1000 + r; }
static NOINLINE int o_during(void) { live = 0; try { try { thr_obj(1); } catch (Obj &) { try { thr_obj(2); } catch (Obj &) { if (live != 2) return -live; } if (live != 1) return -10 - live; throw; } } catch (Obj &) { return live; } return -1; }
struct Unc { int *p; Unc(int *q) : p(q) {} ~Unc() { *p = *p * 10 + uncaught_count(); try { thr(1); } catch (int) { *p = *p * 10 + uncaught_count(); } } };
static NOINLINE int o_uncaught(void) { int r = 0; try { Unc a(&r); try { Unc b(&r); thr(3); } catch (int) { r = r * 10 + uncaught_count(); throw; } } catch (int) { r = r * 10 + uncaught_count(); } return r; }
struct Thrower { ~Thrower() noexcept(false) { throw 5; } };
static NOINLINE int o_dtor_throw(void) { try { try { Thrower t; sink = 0; } catch (int e) { throw e + 1; } } catch (int e) { return e; } return 0; }

/* 4. スレッド */
struct Th { int seed, sum; };
static DWORD __stdcall thread_proc(void *a) { Th *t = (Th *)a; for (int i = 0; i < 3000; i++) { int k = 6 + (t->seed + i) % 50; try { try { try { thr(k); } catch (int) { t->sum += r_three(3) - 9; throw; } } catch (int) { throw; } } catch (int e) { t->sum += e - k; } t->sum += r_inner_twice(1) - 111; } return 0; }
static NOINLINE int t_threads(void) { Th t[4] = {{1, 0}, {2, 0}, {3, 0}, {4, 0}}; void *h[4]; int s = 0; for (int i = 0; i < 4; i++) h[i] = CreateThread(0, 0, thread_proc, &t[i], 0, 0); for (int i = 0; i < 4; i++) { WaitForSingleObject(h[i], (DWORD)-1); CloseHandle(h[i]); s += t[i].sum; } return s; }
static DWORD __stdcall in_catch_proc(void *a) { *(int *)a = r_basic(8); return 0; }
static NOINLINE int t_in_catch(void) { int v = 0; try { try { thr(7); } catch (int) { void *h = CreateThread(0, 0, in_catch_proc, &v, 0, 0); WaitForSingleObject(h, (DWORD)-1); CloseHandle(h); throw; } } catch (int e) { return v * 10 + e; } return 0; }

/* exception_ptr で別のスレッドへ渡して投げ直す */
#ifdef EHX_MSVC
struct PtrThread { const std::exception_ptr *ptr; int value; };

static DWORD __stdcall ptr_proc(void *arg)
{
    PtrThread *thread = static_cast<PtrThread *>(arg);
    try {
        try { std::rethrow_exception(*thread->ptr); }
        catch (Obj &o) { o.v++; throw; }
    } catch (Obj &o) { thread->value = o.v; }
    return 0;
}

static NOINLINE int t_exception_ptr()
{
    live = 0;
    std::exception_ptr p;
    PtrThread thread = {&p, 0};
    try {
        try { thr_obj(40); }
        catch (...) { p = std::current_exception(); throw; }
    } catch (Obj &) {}
    HANDLE handle = CreateThread(0, 0, ptr_proc, &thread, 0, 0);
    WaitForSingleObject(handle, INFINITE);
    CloseHandle(handle);
    try { std::rethrow_exception(p); }
    catch (Obj &) { thread.value = thread.value * 10 + 1; }
    p = nullptr;
    return thread.value * 10 + live;
}
#else
static DWORD __stdcall ptr_proc(void *a) { void **t = (void **)a; try { try { __ExceptionPtrRethrow(t[0]); } catch (Obj &o) { o.v++; throw; } } catch (Obj &o) { *(int *)t[1] = o.v; } return 0; }
static NOINLINE int t_exception_ptr(void)
{
    void *p[2]; int v = 0; void *a[2] = {p, &v}; live = 0; __ExceptionPtrCreate(p);
    try { try { thr_obj(40); } catch (...) { __ExceptionPtrCurrentException(p); throw; } } catch (Obj &) {}
    void *h = CreateThread(0, 0, ptr_proc, a, 0, 0); WaitForSingleObject(h, (DWORD)-1); CloseHandle(h);
    try { __ExceptionPtrRethrow(p); } catch (Obj &) { v = v * 10 + 1; }
    __ExceptionPtrDestroy(p); return v * 10 + live;
}

#endif

/* 5. SEH との混ざり */
static NOINLINE int s_cxx_pass(int n) { __try { r_out(n); } __except (_exception_code() == 0xe06d7363) { return 1; } return 0; }
static NOINLINE int s_finally_impl(int n) { __try { thr(n); } __finally { order = order * 10 + 7 + !!_abnormal_termination(); } return 0; }
static NOINLINE int s_finally(int n) { order = 0; try { try { s_finally_impl(n); } catch (int) { s_finally_impl(0); throw; } } catch (int e) { return order * 10 + e; } return -1; }
static NOINLINE int s_in_catch_impl(void) { __try { seh(0xe0000001); } __except (1) { return 4; } return 0; }
static NOINLINE int s_in_catch(int n) { try { try { thr(n); } catch (int) { sink = s_in_catch_impl(); throw; } } catch (int e) { return e * 10 + sink; } return 0; }
static NOINLINE void s_from_catch_impl(int n) { try { try { thr(n); } catch (int) { seh(0xe0000002); } } catch (int) { order = 9; } }
static NOINLINE int s_from_catch(int n) { order = 0; __try { s_from_catch_impl(n); } __except (1) { return (int)(_exception_code() & 0xff) * 10 + order; } return -1; }
static NOINLINE int s_filter_throw_impl(int n) { __try { seh(0xe0000003); } __except (r_basic(n) == 1000 + n) { return 6; } return 0; }
static NOINLINE int s_filter_throw(int n) { try { try { thr(n); } catch (int) { sink = s_filter_throw_impl(n); throw; } } catch (int e) { return e * 10 + sink; } return 0; }
static NOINLINE int s_finally_throw_impl(int n) { __try { thr(n); } __finally { sink = r_basic(n + 1) + r_inner_done(1); } return 0; }
static NOINLINE int s_finally_throw(int n) { try { try { s_finally_throw_impl(n); } catch (int) { throw; } } catch (int e) { return sink * 10 + e; } return 0; }
#ifdef EHA /* SEH を C++ の例外に訳すのは /EHa (clang は -fasync-exceptions) のときだけ */
static void __cdecl translate(unsigned int c, EP *) { throw (int)(c & 0xff); }
static NOINLINE int s_translate_impl(void) { try { try { seh(0xe0000007); } catch (int) { throw; } } catch (int e) { return e + 20; } return 0; }
static NOINLINE int s_translate_nested_impl(void) { try { try { thr(3); } catch (int) { seh(0xe0000008); } } catch (int e) { return e + 30; } return 0; }
static NOINLINE int s_translate(void) { auto old = _set_se_translator(translate); int r = s_translate_impl() * 100 + s_translate_nested_impl(); _set_se_translator(old); return r; }
static NOINLINE void s_ellipsis_impl(void) { try { try { seh(0xe0000009); } catch (...) { throw; } } catch (...) { order = order * 10 + 1; throw; } }
static NOINLINE int s_ellipsis(void) { order = 0; __try { s_ellipsis_impl(); } __except (1) { return (int)(_exception_code() & 0xff) * 10 + order; } return -1; }
#endif

/* 6. longjmp (他の物の後始末が関係しない形だけ、規格で決まる) */
#ifndef NO_SETJMP
#ifdef EHX_MSVC
static jmp_buf env;
#define SAVE_JUMP() setjmp(env)
#define JUMP(n) longjmp(env, n)
#else
#define SAVE_JUMP() _setjmp(&env)
#define JUMP(n) longjmp(&env, n)
#ifdef _WIN64
typedef struct __declspec(align(16)) { uptr a[64]; } jb;
#else
typedef struct { int a[16]; } jb;
#endif
extern "C" int __cdecl _setjmp(jb *);
extern "C" __declspec(noreturn) void __cdecl longjmp(jb *, int);
#pragma intrinsic(_setjmp)
static jb env;
#endif
static NOINLINE void do_jump(int n) { JUMP(n); }
static NOINLINE void l_catch(int n) { try { thr(n); } catch (int e) { do_jump(e + 1); } }
static NOINLINE int l_caller(int n) { int volatile r = 0; int v = SAVE_JUMP(); if (!v) { l_catch(n); return -1; } r = v; return r * 100 + r_basic(8) - 1000; }
static NOINLINE void l_nested(int n) { try { try { thr(n); } catch (int e) { try { thr(e + 1); } catch (int f) { do_jump(f); } } } catch (int) { do_jump(99); } }
static NOINLINE int l_nested_caller(int n) { int v = SAVE_JUMP(); if (!v) { l_nested(n); return -1; } return v * 10 + (r_inner_done(1) == 102); }
static NOINLINE int l_same(int n)
{
    int volatile s = 0, k = 0; int v = SAVE_JUMP(); s = s * 10 + v;
    if (k < 3) { k = k + 1; try { try { thr(n + k); } catch (int e) { do_jump(e); } } catch (int) { return -1; } }
    try { try { thr(n); } catch (int) { throw; } } catch (int e) { return s * 10 + e; }
    return -2;
}
static NOINLINE int l_many(void) { int volatile s = 0, i = 0; int v = SAVE_JUMP(); if (v) s = s + v; i = i + 1; if (i <= 2000) l_nested(1); return s; }
/* 後始末のある関数を飛び越す longjmp。Windows は x86 の /EHsc でも後始末を呼ぶ */
/* 後始末のある枠を飛び越す longjmp。規格では未定義で、MSVC は /EH で後始末を呼ぶと決めている */
static NOINLINE void l_dtor_impl(int n) { Mark m(1); try { Mark k(2); thr(n); } catch (int e) { Mark l(3); try { thr_obj(e); } catch (Obj &) { do_jump(e); } } }
static NOINLINE int l_dtor(int n) { order = 0; int v = SAVE_JUMP(); if (!v) { l_dtor_impl(n); return -1; } return order * 10 + v; }
#endif

/* 7. terminate で終わる形 */
static void __cdecl on_terminate(void) { char b[] = "terminate u?\r\n"; int n = uncaught_count(); if (n >= 0 && n < 10) b[11] = (char)('0' + n); out(b); ExitProcess(0); } /* u の後は uncaught_exceptions の値 */
/* MSVC の起動のコードが置く受け口と同じ役目 */
static long __stdcall on_unhandled(EP *ep) { if (ep->ExceptionRecord->ExceptionCode == 0xe06d7363) terminate(); return 0; }
static NOINLINE int e_noexcept_impl(int n) noexcept { try { thr(n); } catch (int) { throw; } return 0; }
static NOINLINE int e_noexcept(int n) { try { return e_noexcept_impl(n); } catch (int) { return -1; } }
struct Bad { ~Bad() noexcept(false) { throw 1; } };
static NOINLINE int e_double(int n) { try { Bad b; thr(n); } catch (int) { return -1; } return -2; }
static NOINLINE int e_none(void) { try { again(); } catch (...) { return -1; } return -2; }
static NOINLINE int e_uncaught(int n) { try { thr(n); } catch (int) { throw; } return 0; }

static NOINLINE void u_finally_replace_impl()
{
    __try { thr(4); }
    __finally { thr(7); }
}

static NOINLINE int u_finally_target()
{
    try { u_finally_replace_impl(); }
    catch (int e) { return -e; }
    return -1;
}

/* 4 を受ける所へ巻き戻す途中の __finally が 7 を投げ、同じ catch が 7 を受ける */
static NOINLINE int u_finally_replace()
{
    try {
        try { return u_finally_target(); }
        catch (int e) { if (e == 7) throw; return -e; }
    } catch (int e) { return e; }
    return -1;
}

struct UnwindCatch {
    int *trace;
    ~UnwindCatch() {
        try { thr(6); }
        catch (int e) { *trace = e; }
    }
};

static NOINLINE int u_dtor_catch()
{
    int trace = 0;
    try {
        try { UnwindCatch marker{&trace}; thr(4); }
        catch (int) { throw; }
    } catch (int e) { return trace * 10 + e; }
    return -1;
}

static NOINLINE void u_catch_finally_impl(int *trace)
{
    __try { again(); }
    __finally { *trace = _abnormal_termination() ? 6 : 1; }
}

static NOINLINE int u_catch_finally()
{
    int trace = 0;
    try {
        try { thr(4); }
        catch (int) { u_catch_finally_impl(&trace); }
    } catch (int e) { return trace * 10 + e; }
    return -1;
}

static NOINLINE int u_nested_filter()
{
    __try { seh(0xe0000012); }
    __except (_exception_code() == 0xe0000012 ? 1 : 0) { return 1; }
    return 0;
}

static NOINLINE int u_filter_exception()
{
    __try { seh(0xe0000011); }
    __except (_exception_code() == 0xe0000011 && u_nested_filter()) { return 11; }
    return -1;
}

#if defined(EHX_MSVC) && !defined(NO_SETJMP)
static NOINLINE void u_jump_finally_impl()
{
    __try { seh(0xe0000013); }
    __finally { do_jump(_abnormal_termination() ? 7 : 1); }
}

static NOINLINE void u_jump_target()
{
    __try { u_jump_finally_impl(); }
    __except (_exception_code() == 0xe0000013 ? 1 : 0) {}
}

static NOINLINE int u_jump_finally()
{
    if (int value = SAVE_JUMP()) return value * 10 + r_basic(9) - 1000;
    u_jump_target();
    return -1;
}
#endif

/* 捨てられた巻き戻しの後: 4 (int) を外の catch へ巻き戻す途中の __finally が long を投げ、間の関数が受ける。4 は捨てられる */
static NOINLINE void w_throw_long(long n) { if (n) throw n; sink++; }
static NOINLINE void w_finally_long(int n) { __try { thr(n); } __finally { w_throw_long(n + 3); } }
static NOINLINE void w_finally_obj(int n) { __try { thr_obj(n); } __finally { w_throw_long(n + 3); } }
static NOINLINE int w_mid(int n) { try { w_finally_long(n); } catch (long e) { return (int)e; } return -1; }
static NOINLINE int w_abandon(int n) { try { return w_mid(n); } catch (int e) { return -e; } }
static NOINLINE int w_abandon_uncaught(void) { int r = w_abandon(4); return r * 100 + uncaught_count(); }
static NOINLINE int w_abandon_rethrow(void) { int a = w_abandon(4), b = r_three(7); return a * 1000 + b; }
/* catch の中で巻き戻しが捨てられ、その後の throw; は外側の例外 (9) を投げ直す */
static NOINLINE int w_in_catch(void) { int a = 0; try { try { thr(9); } catch (int) { a = w_abandon(4); throw; } } catch (int e) { return a * 10 + e; } return -1; }
static NOINLINE int w_in_catch_helper(void) { int a = 0; try { try { thr(9); } catch (int) { a = w_abandon(4); again(); } } catch (int e) { return a * 10 + e; } return -1; }
static NOINLINE int w_many(void) { int s = 0; for (int i = 0; i < 1000; i++) { try { try { thr(2); } catch (int) { s += w_abandon(1) + 1; throw; } } catch (int e) { s += e; } } return s; }
/* 投げ直しの途中で捨てられる: 間の catch は throw; で、もう一度 long を投げ直す */
static NOINLINE int w_mid_rethrow(int n) { try { try { w_finally_long(n); } catch (long) { throw; } } catch (long e) { return (int)e * 2; } return -1; }
static NOINLINE int w_rethrow_long(void) { try { return w_mid_rethrow(4); } catch (int e) { return -e; } }
/* 捨てられた例外の物の後始末の数 (Windows に聞く) */
static NOINLINE int w_obj_mid(int n) { try { w_finally_obj(n); } catch (long e) { return (int)e; } return -1; }
static NOINLINE int w_obj_life(void) { int r; live = 0; try { r = w_obj_mid(4); } catch (Obj &) { return -1; } r = r * 100 + live; try { try { thr_obj(5); } catch (Obj &) { throw; } } catch (Obj &o) { r = r * 10 + o.v; } return r * 100 + live; }
/* __finally の中で投げて受けてから、元の巻き戻しが続く */
static NOINLINE int w_quiet(int n) { try { thr(n); } catch (int e) { return e; } return 0; }
static NOINLINE void w_finally_quiet_impl(int n) { __try { thr(n); } __finally { order = order * 10 + w_quiet(n + 1); } }
static NOINLINE int w_finally_quiet(void) { order = 0; try { try { w_finally_quiet_impl(4); } catch (int) { throw; } } catch (int e) { return order * 100 + e * 10 + uncaught_count(); } return -1; }
/* 後始末の中で投げ直しを含めて受ける */
static NOINLINE int w_rethrow_once(int n) { try { try { thr(n); } catch (int) { throw; } } catch (int e) { return e; } return 0; }
struct DtorRethrow { ~DtorRethrow() { order = order * 10 + w_rethrow_once(3); } };
static NOINLINE int w_dtor_rethrow(void) { order = 0; try { try { DtorRethrow d; thr(8); } catch (int) { DtorRethrow d; throw; } } catch (int e) { return order * 10 + e; } return -1; }
/* 後始末の中の __except */
static NOINLINE int w_seh_quiet(void) { __try { seh(0xe0000021); } __except (1) { return 5; } return 0; }
struct DtorSeh { ~DtorSeh() { order = order * 10 + w_seh_quiet(); } };
static NOINLINE int w_dtor_seh(void) { order = 0; try { try { DtorSeh d; thr(8); } catch (int) { throw; } } catch (int e) { return order * 10 + e; } return -1; }
/* フィルターの中で C++ の例外を投げて受け、受け手は外側の catch。投げ直しも元の物になる */
static NOINLINE int w_filter(void) { order = order * 10 + w_rethrow_once(6); return 0; }
static NOINLINE void w_filter_impl(int n) { __try { thr(n); } __except (w_filter()) { order = -1; } }
static NOINLINE int w_filter_cxx(void) { order = 0; try { try { w_filter_impl(8); } catch (int) { throw; } } catch (int e) { return order * 10 + e; } return -1; }
static NOINLINE int w_filter_in_catch(void) { order = 0; try { try { thr(9); } catch (int) { try { w_filter_impl(8); } catch (int) {} throw; } } catch (int e) { return order * 10 + e; } return -1; }
/* __except が受けるとき、間の関数の後始末が呼ばれるか。/EHsc と /EHa、C++ の例外と SEH で違いうるので Windows に聞く */
static NOINLINE void w_mark_cxx(int n) { Mark m(1); thr(n); sink++; }
static NOINLINE void w_mark_seh(int n) { Mark m(2); seh(0xe0000000 + n); thr(0); sink++; }
static NOINLINE int w_except_cxx(void) { order = 0; __try { w_mark_cxx(3); } __except (1) { return order * 10 + 7; } return -1; }
static NOINLINE int w_except_seh(void) { order = 0; __try { w_mark_seh(3); } __except (1) { return order * 10 + 7; } return -1; }
/* catch から return するとき、__finally を通る */
static NOINLINE int w_return_impl(int n) { try { thr(n); } catch (int e) { return e + 1; } return -1; }
static NOINLINE int w_return_finally(int n) { order = 0; __try { return w_return_impl(n); } __finally { order = order * 10 + 3 + !!_abnormal_termination(); } }
static NOINLINE int w_return(void) { int r = w_return_finally(5); return r * 100 + order; }
#ifndef NO_SETJMP
/* C++ の例外の巻き戻しの途中の __finally から longjmp で抜ける。後の投げ直しと uncaught_exceptions も見る */
static NOINLINE void w_jump_impl(int n) { __try { thr(n); } __finally { do_jump(n + 2); } }
static NOINLINE void w_jump_target(int n) { try { w_jump_impl(n); } catch (int) { sink = 0; } }
static NOINLINE int w_jump(void) { if (int v = SAVE_JUMP()) return v * 1000 + r_three(7) * 10 + uncaught_count(); w_jump_target(4); return -1; }
static NOINLINE int w_jump_once(void) { if (int v = SAVE_JUMP()) return v; w_jump_target(4); return -1; }
static NOINLINE int w_jump_in_catch(void) { int a = 0; try { try { thr(9); } catch (int) { a = w_jump_once(); throw; } } catch (int e) { return a * 10 + e; } return -1; }
#endif

/* 巻き戻しのどの段で uncaught_exceptions が数えられるか */
static int seen;
static NOINLINE void see(void) { seen = seen * 10 + uncaught_count(); }
static NOINLINE int see_filter(void) { see(); return 0; }
struct See { ~See() { see(); } };
static NOINLINE void n_finally_impl(int n) { __try { thr(n); } __finally { see(); } }
static NOINLINE int n_finally(void) { seen = 9; try { n_finally_impl(3); } catch (int) { see(); } return seen; }
static NOINLINE void n_filter_impl(int n) { __try { thr(n); } __except (see_filter()) { seen = -1; } }
static NOINLINE int n_filter(void) { seen = 9; try { n_filter_impl(3); } catch (int) { see(); } return seen; }
static NOINLINE void n_dtor_impl(int n) { See s; thr(n); sink++; }
static NOINLINE int n_except(void) { seen = 9; __try { n_dtor_impl(3); } __except (see_filter() + 1) { see(); } return seen; }
static NOINLINE int n_in_catch(void) { seen = 9; try { try { thr(1); } catch (int) { See s; n_dtor_impl(2); } } catch (int) { see(); } return seen; }
/* 後始末の中で、別の後始末を呼ぶ巻き戻し */
struct SeeNest { ~SeeNest() { see(); try { n_dtor_impl(5); } catch (int) { see(); } see(); } };
static NOINLINE int n_nest(void) { seen = 9; try { SeeNest s; thr(3); } catch (int) { see(); } return seen; }
#ifdef EHA
static void __cdecl translate_see(unsigned int c, EP *) { see(); throw (int)(c & 0xff); }
static NOINLINE int n_translate_impl(void) { try { See s; seh(0xe0000007); } catch (int e) { see(); return e; } return 0; }
static NOINLINE int n_translate(void) { seen = 9; auto old = _set_se_translator(translate_see); int r = n_translate_impl(); _set_se_translator(old); return seen * 10 + r; }
/* 後始末から SEH の例外が外へ出る。後始末は 1 回だけか */
struct Raiser { ~Raiser() { order = order * 10 + 1; seh(0xe0000022); } };
static NOINLINE void n_raise_impl(int n) { Mark m(2); try { Raiser r; thr(n); } catch (int) { order = order * 10 + 9; } }
static NOINLINE int n_raise(void) { order = 0; __try { n_raise_impl(3); } __except (1) { return order * 10 + (int)(_exception_code() & 0xf); } return -1; }
#endif
#if defined(EHX_MSVC) && defined(_M_IX86) && !defined(NO_SETJMP)
/* x86 の RtlUnwind の記録のコードごとに、間の関数の後始末が呼ばれるか。呼ばれたら 1 */
static jmp_buf unwind_env;
static NOINLINE void n_code_leaf(void *target, DWORD code)
{
    EXCEPTION_RECORD rec = {};
    rec.ExceptionCode = code;
    order = 0;
    RtlUnwind(target, 0, code ? &rec : 0, 0);
    seen = order;
    longjmp(unwind_env, 1); /* もう巻き戻してあるので、戻るだけ */
}
static NOINLINE void n_code_mid(void *target, DWORD code) { Mark m(1); n_code_leaf(target, code); sink++; }
static NOINLINE int n_code(DWORD code)
{
    __try { if (!setjmp(unwind_env)) n_code_mid((void *)__readfsdword(0), code); }
    __except (0) {}
    return seen;
}
static NOINLINE int n_codes(void) { return 900000 + n_code(0) * 10000 + n_code(0xc0000027) * 1000 + n_code(0x80000026) * 100 + n_code(0xe06d7363) * 10 + n_code(0xe0000001); }
#endif

/* ---- 処理の順番 ---- 値でなく順番を文字列で見る。部品を組み合わせて形を作り、出力の全行を Windows と比べる。
 * +n 投げる物を作る  =n 写す  -n 消す  c(n) 受けた  r 投げ直す  F(k,n) k 番のフィルターが見た (n は SEH の番号、C++ は x)
 * x(n) __except の中  f(k,a) k 番の __finally (a は異常な終わり)  d(n) 手元の物の後始末  j longjmp で戻った  uN その時の数 */
static char trace[600], *tp;
static NOINLINE void tc(char c) { if (tp < trace + sizeof(trace) - 40) *tp++ = c; *tp = 0; }
static NOINLINE void ts(const char *s) { while (*s) tc(*s++); }
static NOINLINE void tn(const char *a, int n, const char *b) { ts(a); if (tp < trace + sizeof(trace) - 40) tp = num(tp, n); ts(b); }
static NOINLINE void tu(void) { tn("u", uncaught_count(), " "); }
struct X { int v; X(int n) : v(n) { tn("+", v, " "); } X(const X &o) : v(o.v) { tn("=", v, " "); } ~X() { tn("-", v, " "); } };
typedef void (*fn)(void);
static NOINLINE void tcode(DWORD c) { if (c == 0xe06d7363) tc('x'); else tn("", (int)(c & 0xffff), ""); }
static NOINLINE int flt(int k, DWORD c, int ret, fn in) { tn("F(", k, ","); tcode(c); ts(") "); if (in) in(); return ret; }
static NOINLINE void done(DWORD c) { ts("x("); tcode(c); ts(") "); tu(); }
static NOINLINE void ffin(int k, int a, fn in) { tn("f(", k, ","); tn("", a ? 1 : 0, ") "); tu(); if (in) in(); }
struct D { int n; fn in; D(int k, fn f = 0) : n(k), in(f) {} ~D() { tn("d(", n, ") "); tu(); if (in) in(); } };
/* in はフィルターの 1 回目だけ呼ぶ (中で投げると、同じフィルターがもう一度呼ばれる) */
static NOINLINE fn once(fn volatile *f) { fn v = *f; *f = 0; return v; }
static NOINLINE void sx(int k, fn a, fn in = 0, int ret = 1) { fn volatile f = in; __try { a(); } __except (flt(k, _exception_code(), ret, once(&f))) { done(_exception_code()); } }
static NOINLINE void sf(int k, fn a, fn b = 0) { __try { a(); } __finally { ffin(k, _abnormal_termination(), b); } }
static NOINLINE void cx(fn a, fn b = 0) { try { a(); } catch (X &e) { tn("c(", e.v, ") "); if (b) b(); } tu(); }
static NOINLINE void cxd(fn a, fn b) { try { a(); } catch (X &e) { D d(8); tn("c(", e.v, ") "); if (b) b(); } tu(); }
static NOINLINE void cv(fn a, fn b = 0) { try { a(); } catch (X e) { tn("v(", e.v, ") "); if (b) b(); } tu(); }
static NOINLINE void ca(fn a, fn b = 0) { try { a(); } catch (...) { ts("c(...) "); if (b) b(); } tu(); }
static NOINLINE void ci(fn a) { try { a(); } catch (int) { ts("c(int) "); } tu(); }
static NOINLINE void dd(int k, fn a, fn in = 0) { D d(k, in); a(); sink++; }
/* 1 つの関数の中に、catch を抜ける投げ直しと外の try がある形 */
static NOINLINE void same(fn a, fn b) { try { try { a(); } catch (X &e) { D d(8); tn("c(", e.v, ") "); b(); } } catch (int) { ts("c(int) "); } catch (X &e) { tn("C(", e.v, ") "); } tu(); }
static NOINLINE void nop(void) { sink++; }
static NOINLINE void x1(void) { if (!sink || sink) throw X(1); }
static NOINLINE void x2(void) { if (!sink || sink) throw X(2); }
static NOINLINE void x3(void) { if (!sink || sink) throw X(3); }
static NOINLINE void s1(void) { RaiseException(0xe0000001, 0, 0, 0); }
static NOINLINE void s2(void) { RaiseException(0xe0000002, 0, 0, 0); }
static NOINLINE void re(void) { ts("r "); throw; }
#ifndef NO_SETJMP
static NOINLINE void jm(void) { do_jump(3); }
/* 1 つの関数の中で catch を 3 つ重ね、at 番目の深さで外へ投げ直す (at が 0 なら、内側から順に 2 回投げ直す) */
static NOINLINE void nest(int at, fn in = 0) {
    try {
        try { x1(); }
        catch (X &e) {
            D d(1); tn("c(", e.v, ") ");
            try { x2(); }
            catch (X &f) {
                D d(2); tn("c(", f.v, ") ");
                try { x3(); }
                catch (X &g) { D d(3); tn("c(", g.v, ") "); if (in) in(); if (at == 3 || !at) re(); }
                if (at == 2) re();
            }
            if (at == 1) re();
        }
    } catch (X &e) { tn("C(", e.v, ") "); if (!at) re(); }
    tu();
}
/* catch・__finally の中から return で抜ける */
static NOINLINE int leave_ret(int k) { try { x1(); } catch (X e) { D d(4); tn("v(", e.v, ") "); if (k) return e.v; } return 9; }
static NOINLINE int leave_ret2(void) { try { x1(); } catch (X &) { try { x2(); } catch (X e) { D d(4); return e.v; } } return 9; }
static NOINLINE void withjump(fn a) { if (SAVE_JUMP()) { ts("j "); tu(); return; } a(); }
#endif
static NOINLINE void show_trace(const char *name, fn a)
{
    tp = trace; *tp = 0; sx(9, a); tu(); ts("\r\n");
    out(name); out(": "); out(trace);
}
#define L(name, ...) do { if (++cur == only || !only) show_trace(#name, [] { __VA_ARGS__; }); } while (0)
#define G(...) [] { __VA_ARGS__; }
static void traces(void)
{
    /* 投げ直しを受ける所が catch の中に無い。catch を抜けるのと、外のフィルターのどちらが先か */
    L(re_out, ca(x1, re)); L(re_out_dtor, cxd(x1, re)); L(re_out_cx, cx(G(cxd(x1, re)))); L(re_out_fin, sf(1, G(cxd(x1, re))));
    L(re_out_filter, cx(G(sx(1, G(cxd(x1, re)), 0, 0)))); L(re_out_two, cx(G(cxd(G(cxd(x1, re)), re)))); L(re_same, same(x1, re)); L(re_same_out, cx(G(same(x1, G(sf(1, re))))));
    L(re_through, cx(G(sf(1, G(ca(x1, re)))))); L(re_through_cxx, cx(G(sf(1, G(ca(x1, re)), G(cx(x2)))))); L(re_through_seh, cx(G(sf(1, G(ca(x1, re)), G(sx(2, s2))))));
    L(re_through_new, cx(G(sf(1, G(ca(x1, re)), x2)))); L(re_through_newseh, cx(G(sf(1, G(ca(x1, re)), s2)))); L(re_through_newseh2, sx(2, G(cx(G(sf(1, G(cxd(x1, re)), s2))))));
    L(re_value, cv(G(cv(x1, re)))); L(re_nested_try, cx(x1, G(ci(re)))); L(re_nested_try_out, cx(G(cxd(x1, G(ci(re)))))); L(re_dtor_in, cx(G(cx(x1, G(dd(4, re))))));
    L(re_in_seh, cx(x1, G(sx(1, re)))); L(re_in_seh_dtor, cx(x1, G(sx(1, G(dd(4, re)))))); L(re_in_seh_ci, cx(x1, G(sx(1, G(ci(re)))))); L(re_in_cx, cx(x1, G(cx(re)))); L(re_in_cx_after, cx(x1, G(cx(re); tu(); cx(x2))));
    L(re_in_fin, cx(x1, G(cx(G(sf(1, x2, re)))))); L(re_in_flt, cx(x1, G(sx(1, s1, re)))); L(re_after_inner, cx(G(cx(x1, G(cx(x2); re())))));
    L(re_seh_between, cx(G(cx(x1, G(sx(1, s1); re())))));
    /* catch の中から別の例外で抜ける */
    L(re_second, cx(G(cx(G(sf(1, x1, x2)), re)))); L(re_second_any, cx(G(ca(G(sf(1, x1, x2)), re)))); L(re_second_seh, sx(9, G(ca(G(sf(1, x1, s2)), re))));
    L(re_value_dtor, cx(G(cv(x1, G(dd(5, re, G(cx(x2)))))))); L(nest_0, cx(G(nest(0)))); L(nest_1, nest(1)); L(nest_2, nest(2)); L(nest_3, nest(3)); L(nest_4, nest(4));
    L(nest_fin, nest(2, G(cx(G(sf(1, x1, x3)))))); L(nest_seh, nest(1, G(sx(1, x3)))); L(nest_twice, nest(1); nest(2, G(cx(x1))); nest(3, G(nest(1))));
    L(new_out, cxd(x1, x2));
    L(leave_ret, tn("=", leave_ret(1), " "); tn("=", leave_ret(0), " "); tn("=", leave_ret2(), " ")); L(leave_3, cx(G(cx(x1, G(cx(x2, G(sf(1, x3, G(cx(x1)))))))))); L(leave_ret_fin, cx(G(cx(x3, G(cx(G(sf(1, x1, G(tn("=", leave_ret2(), " "))))); re()))))); L(new_out_cx, cx(G(cxd(x1, x2)))); L(new_out_seh, cxd(x1, s2)); L(new_same, same(x1, x2)); L(new_fin, cx(G(cx(x1, G(sf(1, x2, x3))))));
    L(leave_deep, cx(x3, G(cx(G(cx(x1, G(sf(1, x2)))))))); L(leave_deep_seh, cx(x3, G(sx(2, G(cx(x1, G(sf(1, s2)))))))); L(leave_value, cx(G(cv(x1, x2))));
    /* __except が C++ の例外を受ける */
    L(seh_cxx, sx(1, x1)); L(seh_cxx_dtor, sx(1, G(dd(4, x1)))); L(seh_cxx_fin, sx(1, G(sf(2, x1)))); L(fin_seh_cxx, sx(1, G(sf(1, s1, x2)))); L(fin_cxx_cxx, cx(G(sf(1, x1, x2)))); L(fin_cxx_seh, sx(1, G(sf(1, x1, s2))));
    L(fin_twice, cx(G(sf(2, G(sf(1, x1, x2)), x3)))); L(fin_cxx_same, sx(1, G(sf(1, x1, x1))));
    L(flt_seh_thr, sx(1, s1, x2)); L(flt_cxx_raise, sx(1, x1, s2)); L(flt_cxx_thr, sx(1, x1, x2)); L(flt_cxx_thr_cx, cx(G(sx(1, x1, x2)))); L(flt_caught, sx(1, x1, G(cx(x2); sx(2, s2)))); L(flt_caught_no, cx(G(sx(1, x1, G(cx(x2)), 0))));
    L(flt_re, cx(x3, G(sx(1, x1, x2)))); L(flt_re_again, cx(G(cx(x3, G(sx(1, x1, G(cx(x2))); re()))))); L(seh_in_dtor, cx(G(dd(4, x1, G(sx(1, x2))))));
    L(seh_exc_rethrown, sx(1, G(cx(G(cx(x1, re)), re)))); L(seh_exc_in_catch, cx(x1, G(sx(1, x2))));
    /* 後始末の中 */
    L(dtor_in, cx(G(dd(4, x1, G(cx(x2)))))); L(dtor_in_re, cx(G(dd(4, x1, G(cx(G(cxd(x2, re)))))))); L(dtor_in_fin, cx(G(dd(4, x1, G(cx(G(sf(1, x2, x3)))))))); L(dtor_deep, cx(G(dd(4, x1, G(cx(G(dd(5, x2, G(cx(x3)))))))))); L(dtor_in_seh, cx(G(dd(4, x1, G(sx(1, s2))))));
    L(where, cx(G(sx(1, G(dd(4, x1)), tu, 0)))); L(seh_dtor, sx(1, G(dd(4, s1))));
#ifdef EHA
    L(any_seh, ca(s1)); L(any_seh_re, sx(1, G(ca(s1, re)))); L(any_seh_re_dtor, sx(1, G(ca(G(dd(4, s1)), G(dd(5, re)))))); L(any_seh_new, cx(G(ca(s1, x2)))); L(any_seh_fin, ca(G(sf(1, x1, s2)))); L(any_seh_two, ca(G(ca(s1, re))));
#endif
#ifndef NO_SETJMP
    L(lj_plain, withjump(G(sf(1, G(dd(4, jm)))))); L(lj_fin, withjump(G(cx(G(sf(1, x1, jm)))))); L(lj_fin_seh, withjump(G(sx(1, G(sf(1, s1, jm)))))); L(lj_dtor, withjump(G(cx(G(dd(4, x1, jm)))))); L(lj_catch, withjump(G(cx(x1, jm)))); L(lj_catch_dtor, withjump(G(cxd(x1, jm))));
    L(lj_catch_fin, withjump(G(cx(x1, G(sf(1, x2, jm)))))); L(lj_flt, withjump(G(sx(1, s1, jm)))); L(lj_flt_cxx, withjump(G(sx(1, x1, jm)))); L(lj_re_through, withjump(G(cx(G(sf(1, G(ca(x1, re)), jm)))))); L(lj_re_catch, cx(G(cx(x3, G(withjump(G(cx(x1, jm))); re())))));
    L(lj_in_catch, cx(x1, G(withjump(jm)))); L(lj_re_through_in, cx(G(cx(x3, G(withjump(G(cx(G(sf(1, G(ca(x1, re)), jm))))); re())))));
#endif
}

int main(void)
{
#ifdef EHX_MSVC
    SetErrorMode(SEM_NOGPFAULTERRORBOX);
#endif
    { const char *c = GetCommandLineA(); while (*c) c++; int k = 1; while (c[-1] == ' ') c--; while (c[-1] >= '0' && c[-1] <= '9') { only += (*--c - '0') * k; k *= 10; } if (c[-1] != ' ') only = 0; }
    if (only >= 100) { set_terminate(on_terminate); SetUnhandledExceptionFilter(on_unhandled); switch (only) { case 100: e_noexcept(1); case 101: e_double(1); case 102: e_none(); case 103: e_uncaught(1); } out("NG terminate されない\r\n"); ExitProcess(1); }
    T("r_basic(3)", r_basic(3), 3); T("r_basic(9)", r_basic(9), 1009);
    T("r_types", r_types(5), 106); T("r_byvalue", r_byvalue(5), 105); T("r_ellipsis", r_ellipsis(6), 6);
    T("r_three", r_three(7), 21); T("r_helper", (order = 0, r_helper(8) * 10000 + order), 151111);
    T("r_new", r_new(4), 8); T("r_new_same", r_new_same(4), 5);
    T("r_regs", r_regs(11, 22, 33, 44), r_regs_want(11, 22, 33, 44));
    T("r_inner_done", r_inner_done(2), 203); T("r_inner_new", r_inner_new(2), 4); T("r_inner_twice", r_inner_twice(2), 222);
    T("r_inner_out", r_inner_out(2), 3); T("r_through", r_through(2), 7); T("r_out", r_out_caller(5), 3425);
    T("r_alloca", r_alloca(5), 53); T("r_many", r_many(4000), 4000 * 2 + 4000 * 6 + 6000); T("r_loop", r_loop(20000), 180000);
    T("r_recursive", r_recursive_caller(6), 8);
    T("j_return", (order = 0, j_return(4) * 1000 + order), 5321);
    T("j_goto", j_goto(4), 40); T("j_continue", j_continue(9), 12); T("j_then_throw", j_then_throw(3), 345);
    T("o_life", o_life(), 106 + 105 + 5 + 10); T("o_during", o_during() * 10 + live, 10);
    T("o_uncaught", o_uncaught(), 110110); T("o_dtor_throw", o_dtor_throw(), 6);
    T("t_threads", t_threads(), 0); T("t_in_catch", t_in_catch(), 10087); T("t_exception_ptr", t_exception_ptr(), 4110);
    T("s_cxx_pass", s_cxx_pass(3), 1); T("s_finally", s_finally(3), 873); T("s_in_catch", s_in_catch(3), 34);
    T("s_filter_throw", s_filter_throw(7), 76); T("s_finally_throw", s_finally_throw(6), (1007 + 102) * 10 + 6);
    T("s_from_catch", s_from_catch(3), 20);
#ifdef EHA
    T("s_translate", s_translate(), 2738); T("s_ellipsis", s_ellipsis(), 91);
#endif
#ifndef NO_SETJMP
    T("l_caller", l_caller(4), 508); T("l_nested", l_nested_caller(4), 51); T("l_same", l_same(4), 5674); T("l_many", l_many(), 4000); T("l_dtor", l_dtor(4), 2314);
#endif
    T("last r_basic", r_basic(9), 1009); T("uncaught", uncaught_count(), 0);
    T("u_finally_replace", u_finally_replace(), -7);
    T("u_dtor_catch", u_dtor_catch(), 64);
    T("u_catch_finally", u_catch_finally(), 64);
    T("u_filter_exception", u_filter_exception(), 11);
#if defined(EHX_MSVC) && !defined(NO_SETJMP)
    T("u_jump_finally", u_jump_finally(), 79);
#endif
    T("w_abandon", w_abandon(4), 7); T("w_abandon_uncaught", w_abandon_uncaught(), 700); T("w_abandon_rethrow", w_abandon_rethrow(), 7021);
    T("w_in_catch", w_in_catch(), 79); T("w_in_catch_helper", w_in_catch_helper(), 79); T("w_many", w_many(), 7000); T("w_rethrow_long", w_rethrow_long(), 14);
    T("w_obj_life", w_obj_life(), 701501); T("w_finally_quiet", w_finally_quiet(), 540); T("w_dtor_rethrow", w_dtor_rethrow(), 338); T("w_dtor_seh", w_dtor_seh(), 58);
    T("w_filter_cxx", w_filter_cxx(), 68); T("w_filter_in_catch", w_filter_in_catch(), 69);
    T("w_except_cxx", w_except_cxx(), ANY); T("w_except_seh", w_except_seh(), ANY); T("w_return", w_return(), 604);
#ifndef NO_SETJMP
    T("w_jump", w_jump(), 6210); T("w_jump_in_catch", w_jump_in_catch(), 69);
#endif
    T("n_finally", n_finally(), 900); T("n_filter", n_filter(), 900); T("n_except", n_except(), ANY); T("n_in_catch", n_in_catch(), 9110); T("n_nest", n_nest(), 912110);
#ifdef EHA
    T("n_translate", n_translate(), 90107); T("n_raise", n_raise(), 122);
#endif
#if defined(EHX_MSVC) && defined(_M_IX86) && !defined(NO_SETJMP)
    T("n_codes", n_codes(), ANY);
#endif
    traces();
    T("last uncaught", uncaught_count(), 0);
    show("failures", failures, 0);
    ExitProcess(failures); return 0;
}
