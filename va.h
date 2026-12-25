/* addr32: 32 ビットのプロセスの番地の使われ方を VirtualQuery で数える */
#include <windows.h>
#include <stdio.h>
struct va { SIZE_T image, mapped, priv_c, priv_r, freeb, big; unsigned nfree, nfrag, nreg, images; };
static ULONG_PTR va_top(void) { SYSTEM_INFO si; GetSystemInfo(&si); return (ULONG_PTR)si.lpMaximumApplicationAddress; }
static struct va va_walk(int list)
{
    struct va v = {0}; ULONG_PTR a = 0x10000, top = va_top(); MEMORY_BASIC_INFORMATION m; void *base = NULL; SIZE_T whole = 0; DWORD type = 0;
    while (a < top && VirtualQuery((void *)a, &m, sizeof(m)))
    {
        ULONG_PTR next = (ULONG_PTR)m.BaseAddress + m.RegionSize; SIZE_T n = m.RegionSize;
        v.nreg++;
        if (m.State == MEM_FREE || m.AllocationBase != base)
        {
            if (list && base && whole >= (SIZE_T)list << 20) printf("    %08lx %7lu KB %s\n", (ULONG)(ULONG_PTR)base, (ULONG)(whole >> 10), type == MEM_IMAGE ? "image" : type == MEM_MAPPED ? "mapped" : "private");
            if (type == MEM_IMAGE && base) v.images++;
            base = m.State == MEM_FREE ? NULL : m.AllocationBase; whole = 0;
        }
        if (m.State == MEM_FREE) { v.freeb += n; v.nfree++; if (n < 1 << 20) v.nfrag++; if (n > v.big) v.big = n; type = 0; }
        else { whole += n; type = m.Type;
            if (m.Type == MEM_IMAGE) v.image += n; else if (m.Type == MEM_MAPPED) v.mapped += n;
            else if (m.State == MEM_COMMIT) v.priv_c += n; else v.priv_r += n; }
        if (next <= a) break;
        a = next;
    }
    return v;
}
static void va_print(const char *stage, int list)
{
    struct va v = va_walk(list); MEMORYSTATUSEX ms = { sizeof(ms) };
    Sleep(1100); GlobalMemoryStatusEx(&ms);   /* Wine は 1 秒答えを覚える */
    printf("VA %-10s used %5lu image %4lu(%u) mapped %4lu commit %5lu reserve %4lu | free %5lu big %5lu holes %u small %u | gmem avail %I64d of %I64d MB\n", stage,
           (ULONG)((v.image + v.mapped + v.priv_c + v.priv_r) >> 20), (ULONG)(v.image >> 20), v.images, (ULONG)(v.mapped >> 20), (ULONG)(v.priv_c >> 20), (ULONG)(v.priv_r >> 20),
           (ULONG)(v.freeb >> 20), (ULONG)(v.big >> 20), v.nfree, v.nfrag, (LONG64)ms.ullAvailVirtual >> 20, (LONG64)ms.ullTotalVirtual >> 20);
    fflush(stdout);
}
