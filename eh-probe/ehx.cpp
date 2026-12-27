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
static NOINLINE int s_translate(void) { se_func old = _set_se_translator(translate); int r = s_translate_impl() * 100 + s_translate_nested_impl(); _set_se_translator(old); return r; }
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
/* x86 の /EHsc の関数は、longjmp の巻き戻し (C++ の例外でない) では後始末を呼ばない。Windows で確かめていないので合否にしない */
#if defined(_WIN64) || defined(EHA)
#define LDTOR 2314
#else
#define LDTOR ANY
#endif
/* 後始末のある枠を飛び越す longjmp。規格では未定義で、MSVC は /EH で後始末を呼ぶと決めている */
static NOINLINE void l_dtor_impl(int n) { Mark m(1); try { Mark k(2); thr(n); } catch (int e) { Mark l(3); try { thr_obj(e); } catch (Obj &) { do_jump(e); } } }
static NOINLINE int l_dtor(int n) { order = 0; int v = SAVE_JUMP(); if (!v) { l_dtor_impl(n); return -1; } return order * 10 + v; }
#endif

/* 7. terminate で終わる形 */
static void __cdecl on_terminate(void) { out("terminate\r\n"); ExitProcess(0); }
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

/* 内側のハンドラーへ巻き戻す途中で別の例外が外へ抜ける。 */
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
    T("l_caller", l_caller(4), 508); T("l_nested", l_nested_caller(4), 51); T("l_same", l_same(4), 5674); T("l_many", l_many(), 4000); T("l_dtor", l_dtor(4), LDTOR);
#endif
    T("last r_basic", r_basic(9), 1009); T("uncaught", uncaught_count(), 0);
    T("u_finally_replace", u_finally_replace(), ANY);
    T("u_dtor_catch", u_dtor_catch(), 64);
    T("u_catch_finally", u_catch_finally(), 64);
    T("u_filter_exception", u_filter_exception(), 11);
#if defined(EHX_MSVC) && !defined(NO_SETJMP)
    T("u_jump_finally", u_jump_finally(), ANY);
#endif
    show("failures", failures, 0);
    ExitProcess(failures); return 0;
}
