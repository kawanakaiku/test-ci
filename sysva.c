/* sysva: 番地の答え (GetSystemInfo・GlobalMemoryStatusEx・VirtualQuery・VirtualAlloc の失敗) を出す。Windows と Wine の両方で流して比べる */
#include "va.h"
static void gm(const char *s) { MEMORYSTATUSEX m = { sizeof(m) }; MEMORYSTATUS o; struct va v; Sleep(1100); GlobalMemoryStatusEx(&m); GlobalMemoryStatus(&o); v = va_walk(0);
    printf("%s: total %I64u avail と空きの差 %I64d KB, GlobalMemoryStatus total %lu\n", s, m.ullTotalVirtual, ((LONG64)m.ullAvailVirtual - (LONG64)v.freeb) >> 10, (ULONG)o.dwTotalVirtual); }
static void q(const char *s, void *a) { MEMORY_BASIC_INFORMATION m = {0}; SIZE_T r; SetLastError(0); r = VirtualQuery(a, &m, sizeof(m)); printf("query %s %p: ret %lu err %lu state %lx prot %lx type %lx size %lx\n", s, a, (ULONG)r, r ? 0 : GetLastError(), m.State, m.Protect, m.Type, a < (void *)0x10000 ? (ULONG)m.RegionSize : 0); }
static void va(const char *s, void *a, SIZE_T n, DWORD t) { void *p; SetLastError(0); p = VirtualAlloc(a, n, t, PAGE_READWRITE); printf("alloc %s: %s err %lu\n", s, p ? "ok" : "NULL", p ? 0 : GetLastError()); if (p) VirtualFree(p, 0, MEM_RELEASE); }
int main(void)
{
    SYSTEM_INFO si; void *p[600], *t; int n = 0, k; ULONG_PTR top;
    GetSystemInfo(&si); printf("min %p max %p gran %lx\n", si.lpMinimumApplicationAddress, si.lpMaximumApplicationAddress, si.dwAllocationGranularity); top = (ULONG_PTR)si.lpMaximumApplicationAddress;
    gm("始め"); q("0", 0); q("max", (void *)top); q("max+1", (void *)(top + 1)); q("ffff0000", (void *)0xffff0000); q("80000000", (void *)0x80000000);
    va("top-down", NULL, 0x10000, MEM_RESERVE | MEM_COMMIT | MEM_TOP_DOWN);
    t = VirtualAlloc(NULL, 0x10000, MEM_RESERVE | MEM_TOP_DOWN, PAGE_READWRITE); printf("top-down は 2GB より%s\n", (ULONG_PTR)t >> 31 ? "上" : "下");
    va("0", NULL, 0, MEM_RESERVE); va("2GB-64K", NULL, 0x7fff0000, MEM_RESERVE); va("3GB", NULL, 0xc0000000u, MEM_RESERVE); va("ffffffff", NULL, ~0u, MEM_RESERVE); va("最上段の外", (void *)(top + 1 + 0x10000), 0x10000, MEM_RESERVE); va("0xffff0000", (void *)0xffff0000, 0x10000, MEM_RESERVE);
    while (n < 600 && (p[n] = VirtualAlloc(NULL, 64 << 20, MEM_RESERVE, PAGE_NOACCESS))) n++;
    printf("64MB の予約 %s err %lu, 上半分 %s\n", n >= (top >> 31 ? 48 : 20) ? "多い" : "少ない", GetLastError(), n && (ULONG_PTR)p[n - 1] >> 31 ? "使う" : "使わない"); gm("予約の後");
    va("尽きた 64MB", NULL, 64 << 20, MEM_RESERVE); SetLastError(0); { HGLOBAL g = GlobalAlloc(0, 64 << 20); printf("GlobalAlloc %s err %lu\n", g ? "ok" : "NULL", g ? 0 : GetLastError()); } SetLastError(0); { void *g = HeapAlloc(GetProcessHeap(), 0, 64 << 20); printf("HeapAlloc %s\n", g ? "ok" : "NULL"); }
    { HANDLE m = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE | SEC_RESERVE, 0, 64 << 20, NULL); void *v; SetLastError(0); v = MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, 0); printf("MapViewOfFile %s err %lu\n", v ? "ok" : "NULL", v ? 0 : GetLastError()); }
    { HANDLE h; SetLastError(0); h = CreateThread(NULL, 64 << 20, (void *)GetTickCount, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL); printf("CreateThread 64MB %s err %lu\n", h ? "ok" : "NULL", h ? 0 : GetLastError()); }
    for (k = 0; k < n; k++) VirtualFree(p[k], 0, MEM_RELEASE);
    gm("戻した"); return 0;
}
