/* exhaust <9|11|8> <残す MB> [塊 KB]   番地を残りがほぼ無くなるまで取ってから、D3D の作成・Lock/Map を続ける。
 * 落ちずに誤りを返し、放した後はまた動くか。最後に中身の一致も見る。LAA の exe では上半分だけ残す回も行う (残す MB = -1)。 */
#define COBJMACROS
#define INITGUID
#include "va.h"
#include <d3d9.h>
#include <d3d11.h>
#include <stdlib.h>
#include <string.h>
static void *eat[70000]; static SIZE_T eats[70000]; static int neat;
static void grab(SIZE_T block, ULONG_PTR limit)   /* limit: これより下だけ */
{
    MEMORY_BASIC_INFORMATION m; ULONG_PTR a = 0x10000, top = min(va_top(), limit);
    while (a < top && VirtualQuery((void *)a, &m, sizeof(m)))
    {
        ULONG_PTR s = ((ULONG_PTR)m.BaseAddress + 0xffff) & ~0xffff, e = (ULONG_PTR)m.BaseAddress + m.RegionSize;
        if (m.State == MEM_FREE) for (; s + block <= e && s < top && neat < 70000; s += block) if ((eat[neat] = VirtualAlloc((void *)s, block, MEM_RESERVE, PAGE_NOACCESS))) eats[neat++] = block;
        if (e <= a) break; a = e;
    }
}
/* 16MB の塊は放さず、小さい塊から残す分だけ空ける (細切れの番地になる) */
static void drop(SIZE_T bytes) { while (neat && bytes >= eats[neat - 1]) { VirtualFree(eat[--neat], 0, MEM_RELEASE); bytes -= eats[neat]; } }
static int ok, err, wrong, high; static HRESULT codes[16]; static const char *whats[16]; static int ncodes[16];
static void note(const char *what, HRESULT hr)
{
    int i; if (SUCCEEDED(hr)) { ok++; return; } err++;
    for (i = 0; i < 16; i++) { if (!whats[i]) { whats[i] = what; codes[i] = hr; } if (whats[i] == what && codes[i] == hr) { ncodes[i]++; return; } }
}
static void report(const char *stage)
{
    int i; struct va v = va_walk(0);
    printf("%-8s ok %d err %d 中身違い %d 2GB より上 %d | free %lu big %lu KB\n", stage, ok, err, wrong, high, (ULONG)(v.freeb >> 10), (ULONG)(v.big >> 10));
    for (i = 0; i < 16 && whats[i]; i++) printf("   %-22s %08lx x%d\n", whats[i], codes[i], ncodes[i]);
    memset(whats, 0, sizeof(whats)); memset(ncodes, 0, sizeof(ncodes)); ok = err = wrong = high = 0; fflush(stdout);
}
static void check(void *p, SIZE_T n, unsigned c) { SIZE_T i; if ((ULONG_PTR)p >> 31) high++; for (i = 0; i < n; i += 997) if (((BYTE *)p)[i] != (BYTE)c) { wrong++; return; } }
static IDirect3DDevice9 *d9; static ID3D11Device *d11; static ID3D11DeviceContext *ctx;
static void round9(int i)
{
    static const D3DPOOL pools[] = { D3DPOOL_DEFAULT, D3DPOOL_MANAGED, D3DPOOL_SYSTEMMEM };
    D3DPOOL pool = pools[i % 3]; UINT s = 128u << i % 5, y; IDirect3DTexture9 *t = NULL; IDirect3DVertexBuffer9 *b = NULL; IDirect3DSurface9 *rt = NULL, *sys = NULL; D3DLOCKED_RECT r; void *p; HRESULT hr;
    note("CreateTexture", hr = IDirect3DDevice9_CreateTexture(d9, s, s, 1, pool == D3DPOOL_DEFAULT ? D3DUSAGE_DYNAMIC : 0, D3DFMT_A8R8G8B8, pool, &t, NULL));
    if (SUCCEEDED(hr))
    {
        memset(&r, 0, sizeof(r)); note("LockRect", hr = IDirect3DTexture9_LockRect(t, 0, &r, NULL, 0));
        if (SUCCEEDED(hr)) { for (y = 0; y < s; y++) memset((BYTE *)r.pBits + y * r.Pitch, i, s * 4); IDirect3DTexture9_UnlockRect(t, 0);
            note("LockRect again", hr = IDirect3DTexture9_LockRect(t, 0, &r, NULL, 0)); if (SUCCEEDED(hr)) { check(r.pBits, s * 4, i); check((BYTE *)r.pBits + (s - 1) * r.Pitch, s * 4, i); IDirect3DTexture9_UnlockRect(t, 0); } }
        IDirect3DDevice9_SetTexture(d9, 0, (IDirect3DBaseTexture9 *)t); IDirect3DDevice9_SetTexture(d9, 0, NULL); IDirect3DTexture9_Release(t);
    }
    note("CreateVertexBuffer", hr = IDirect3DDevice9_CreateVertexBuffer(d9, 65536u << i % 6, i & 1 ? D3DUSAGE_DYNAMIC : 0, 0, i & 1 ? D3DPOOL_DEFAULT : D3DPOOL_MANAGED, &b, NULL));
    if (SUCCEEDED(hr))
    {
        note("vb Lock", hr = IDirect3DVertexBuffer9_Lock(b, 0, 0, &p, 0));
        if (SUCCEEDED(hr)) { memset(p, i, 65536u << i % 6); IDirect3DVertexBuffer9_Unlock(b); note("vb Lock again", hr = IDirect3DVertexBuffer9_Lock(b, 0, 0, &p, 0)); if (SUCCEEDED(hr)) { check(p, 65536u << i % 6, i); IDirect3DVertexBuffer9_Unlock(b); } }
        IDirect3DVertexBuffer9_Release(b);
    }
    if (SUCCEEDED(IDirect3DDevice9_GetRenderTarget(d9, 0, &rt)))
    {
        note("CreateOffscreen", hr = IDirect3DDevice9_CreateOffscreenPlainSurface(d9, 640, 480, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, NULL));
        if (SUCCEEDED(hr)) { note("GetRenderTargetData", IDirect3DDevice9_GetRenderTargetData(d9, rt, sys)); IDirect3DSurface9_Release(sys); }
        IDirect3DSurface9_Release(rt);
    }
    IDirect3DDevice9_Clear(d9, 0, NULL, D3DCLEAR_TARGET, 0xff000000 | i, 1, 0); note("Present", IDirect3DDevice9_Present(d9, NULL, NULL, NULL, NULL));
}
static void round11(int i)
{
    UINT n = 65536u << i % 7, s = 128u << i % 5, y; D3D11_BUFFER_DESC d = { n, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE }; ID3D11Buffer *b = NULL, *rb = NULL; D3D11_MAPPED_SUBRESOURCE m; HRESULT hr;
    D3D11_TEXTURE2D_DESC t = { s, s, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { 1, 0 }, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ | D3D11_CPU_ACCESS_WRITE }; ID3D11Texture2D *st = NULL;
    note("CreateBuffer", hr = ID3D11Device_CreateBuffer(d11, &d, NULL, &b));
    if (SUCCEEDED(hr))
    {
        note("Map DISCARD", hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m));
        if (SUCCEEDED(hr))
        {
            memset(m.pData, i, n); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b, 0);
            note("Map NO_OVERWRITE", hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b, 0, D3D11_MAP_WRITE_NO_OVERWRITE, 0, &m));
            if (SUCCEEDED(hr)) { memset((BYTE *)m.pData + n / 2, i + 1, n / 4); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b, 0); }
            d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (SUCCEEDED(hr)) { note("CreateBuffer staging", hr = ID3D11Device_CreateBuffer(d11, &d, NULL, &rb));
                if (SUCCEEDED(hr)) { ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)rb, (ID3D11Resource *)b); note("Map READ", hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)rb, 0, D3D11_MAP_READ, 0, &m));
                    if (SUCCEEDED(hr)) { check(m.pData, n / 2, i); check((BYTE *)m.pData + n / 2, n / 4, i + 1); check((BYTE *)m.pData + n / 4 * 3, n / 4, i); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)rb, 0); } ID3D11Buffer_Release(rb); } }
        }
        ID3D11Buffer_Release(b);
    }
    note("CreateTexture2D", hr = ID3D11Device_CreateTexture2D(d11, &t, NULL, &st));
    if (SUCCEEDED(hr))
    {
        note("Map tex WRITE", hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)st, 0, D3D11_MAP_WRITE, 0, &m));
        if (SUCCEEDED(hr)) { for (y = 0; y < s; y++) memset((BYTE *)m.pData + y * m.RowPitch, i, s * 4); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)st, 0);
            note("Map tex READ", hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)st, 0, D3D11_MAP_READ, 0, &m)); if (SUCCEEDED(hr)) { check((BYTE *)m.pData + (s - 1) * m.RowPitch, s * 4, i); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)st, 0); } }
        ID3D11Texture2D_Release(st);
    }
}
int main(int argc, char **argv)
{
    int api = atoi(argv[1]), left = atoi(argv[2]), i, n; SIZE_T block = (argc > 3 ? atoi(argv[3]) : 64) << 10; HRESULT hr; HWND w = CreateWindowA("static", "exhaust", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 640, 480, NULL, NULL, NULL, NULL);
    setvbuf(stdout, NULL, _IONBF, 0);
    if (api == 9)
    {
        IDirect3D9 *d = Direct3DCreate9(D3D_SDK_VERSION); D3DPRESENT_PARAMETERS pp = { 640, 480, D3DFMT_X8R8G8B8, 1, 0, 0, D3DSWAPEFFECT_DISCARD, w, TRUE, FALSE, 0, 0, 0, D3DPRESENT_INTERVAL_IMMEDIATE };
        hr = IDirect3D9_CreateDevice(d, 0, D3DDEVTYPE_HAL, w, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &d9);
    }
    else hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &d11, NULL, &ctx);
    if (FAILED(hr)) { printf("装置が作れない %08lx\n", hr); return 1; }
#define ROUNDS(k) for (n = k, i = 0; i < n; i++) { if (api == 9) round9(i); else round11(i); }
    if (left != -2) { ROUNDS(30) report("普通"); }   /* -2: 貯めが空のまま上だけにする */
    if (left < 0) { grab(1 << 20, 0x7fff0000); grab(0x10000, 0x7fff0000); ROUNDS(60) report("上だけ"); }
    else
    {
        grab(16 << 20, ~0u); grab(1 << 20, ~0u); grab(block, ~0u); drop((SIZE_T)left << 20);
        ROUNDS(120) report("尽きた");
        /* malloc・スレッド・窓も。Windows では NULL と ERROR_NOT_ENOUGH_MEMORY (8) */
        SetLastError(0); { void *p = VirtualAlloc(NULL, 256 << 20, MEM_RESERVE, PAGE_NOACCESS); printf("VirtualAlloc 256MB %p err %lu, malloc 64MB %p\n", p, GetLastError(), malloc(64 << 20)); }
        { HANDLE t = CreateThread(NULL, 64 << 20, (void *)GetTickCount, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL); printf("CreateThread 64MB %p err %lu\n", t, GetLastError()); if (t) WaitForSingleObject(t, 5000); }
    }
    while (neat) VirtualFree(eat[--neat], 0, MEM_RELEASE);
    ROUNDS(60) report("戻した");
    printf("終わり\n"); return 0;
}
