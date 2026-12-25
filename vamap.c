/* vamap <9|11|0> [managed|default] [画像 MB 1024] [場面 50] [一覧の下限 MB 0]
 * 起動の直後・装置の後・画像を読んだ後・場面を N 回変えた後・全部放した後の番地の内訳を出す。 */
#define COBJMACROS
#define INITGUID
#include "va.h"
#include <d3d9.h>
#include <d3d11.h>
#include <string.h>
#include <stdlib.h>
static IDirect3DDevice9 *d9; static ID3D11Device *d11; static ID3D11DeviceContext *ctx; static IDXGISwapChain *sc;
static int managed, fails; static unsigned seed = 1;
static unsigned rnd(void) { seed = seed * 1103515245 + 12345; return seed >> 16 & 0x7fff; }
static void bad(const char *what, HRESULT hr) { if (fails++ < 5) printf("  失敗 %s %08lx\n", what, hr); }
static void fill(void *p, SIZE_T n, unsigned c) { memset(p, c, n); }
static IUnknown *tex(UINT w, UINT h, unsigned c)
{
    HRESULT hr;
    if (d9)
    {
        IDirect3DTexture9 *t = NULL, *s = NULL; D3DLOCKED_RECT r; UINT l, n;
        if (FAILED(hr = IDirect3DDevice9_CreateTexture(d9, w, h, 0, 0, D3DFMT_A8R8G8B8, managed ? D3DPOOL_MANAGED : D3DPOOL_DEFAULT, &t, NULL))) { bad("CreateTexture", hr); return NULL; }
        if (!managed && FAILED(hr = IDirect3DDevice9_CreateTexture(d9, w, h, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &s, NULL))) { bad("staging", hr); IDirect3DTexture9_Release(t); return NULL; }
        if (!s) { s = t; IDirect3DTexture9_AddRef(t); }
        n = IDirect3DTexture9_GetLevelCount(s);
        for (l = 0; l < n; l++)
        {
            if (FAILED(hr = IDirect3DTexture9_LockRect(s, l, &r, NULL, 0))) { bad("LockRect", hr); continue; }
            fill(r.pBits, r.Pitch * max(h >> l, 1), c); IDirect3DTexture9_UnlockRect(s, l);
        }
        if (s != t && FAILED(hr = IDirect3DDevice9_UpdateTexture(d9, (IDirect3DBaseTexture9 *)s, (IDirect3DBaseTexture9 *)t))) bad("UpdateTexture", hr);
        IDirect3DTexture9_Release(s);
        return (IUnknown *)t;
    }
    else
    {
        D3D11_TEXTURE2D_DESC d = { w, h, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE }; D3D11_SUBRESOURCE_DATA i = { 0, w * 4 }; ID3D11Texture2D *t = NULL; void *p = malloc(w * h * 4);
        if (!p) { bad("malloc", 0); return NULL; }
        fill(p, w * h * 4, c); i.pSysMem = p; hr = ID3D11Device_CreateTexture2D(d11, &d, &i, &t); free(p); if (FAILED(hr)) bad("CreateTexture2D", hr);
        return (IUnknown *)t;
    }
}
static IUnknown *buf(UINT size, unsigned c)
{
    HRESULT hr;
    if (d9)
    {
        IDirect3DVertexBuffer9 *b = NULL; void *p;
        if (FAILED(hr = IDirect3DDevice9_CreateVertexBuffer(d9, size, D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT, &b, NULL))) { bad("CreateVertexBuffer", hr); return NULL; }
        if (FAILED(hr = IDirect3DVertexBuffer9_Lock(b, 0, 0, &p, D3DLOCK_DISCARD))) bad("vb Lock", hr); else { fill(p, size, c); IDirect3DVertexBuffer9_Unlock(b); }
        return (IUnknown *)b;
    }
    else
    {
        D3D11_BUFFER_DESC d = { size, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE }; ID3D11Buffer *b = NULL; D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(hr = ID3D11Device_CreateBuffer(d11, &d, NULL, &b))) { bad("CreateBuffer", hr); return NULL; }
        if (FAILED(hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) bad("Map", hr); else { fill(m.pData, size, c); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b, 0); }
        return (IUnknown *)b;
    }
}
static void show(void) { if (d9) { IDirect3DDevice9_Clear(d9, 0, NULL, D3DCLEAR_TARGET, 0xff336699, 1, 0); IDirect3DDevice9_Present(d9, NULL, NULL, NULL, NULL); } else if (sc) IDXGISwapChain_Present(sc, 0, 0); }
int main(int argc, char **argv)
{
    int api = argc > 1 ? atoi(argv[1]) : 9, mb = argc > 3 ? atoi(argv[3]) : 1024, scenes = argc > 4 ? atoi(argv[4]) : 50, list = argc > 5 ? atoi(argv[5]) : 0, i, j, n = 0; HWND w; HRESULT hr = 0;
    IUnknown **t = calloc(4096, sizeof(*t)), *o[64]; DWORD t0;
    managed = argc > 2 && !strcmp(argv[2], "managed");
    va_print("start", list);
    w = CreateWindowA("static", "vamap", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 640, 480, NULL, NULL, NULL, NULL);
    va_print("window", 0);
    if (api == 9)
    {
        IDirect3D9 *d = Direct3DCreate9(D3D_SDK_VERSION); D3DPRESENT_PARAMETERS pp = { 640, 480, D3DFMT_X8R8G8B8, 1, 0, 0, D3DSWAPEFFECT_DISCARD, w, TRUE, TRUE, D3DFMT_D24S8, 0, 0, D3DPRESENT_INTERVAL_IMMEDIATE };
        va_print("create9", 0);
        hr = IDirect3D9_CreateDevice(d, 0, D3DDEVTYPE_HAL, w, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &d9);
    }
    else if (api == 11)
    {
        DXGI_SWAP_CHAIN_DESC s = { { 640, 480, { 0, 0 }, DXGI_FORMAT_R8G8B8A8_UNORM }, { 1, 0 }, DXGI_USAGE_RENDER_TARGET_OUTPUT, 2, w, TRUE };
        hr = D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &s, &sc, &d11, NULL, &ctx);
    }
    if (!api) return 0;
    if (FAILED(hr)) { printf("装置が作れない %08lx\n", hr); return 1; }
    show(); show(); va_print("device", list);
    t0 = GetTickCount();
    for (i = 0; (i + 1) * (managed || d9 ? 16 / 3. : 4) <= mb && i < 4096; i++) if ((t[n] = tex(1024, 1024, i))) n++;
    show(); printf("画像 %d 枚 %lu ms\n", n, GetTickCount() - t0); va_print("textures", list);
    t0 = GetTickCount();
    for (j = 0; j < scenes; j++)
    {
        for (i = 0; i < 24; i++) o[i] = tex(256 << rnd() % 4, 256 << rnd() % 4, j);
        for (; i < 32; i++) o[i] = buf(65536u << rnd() % 8, j);
        show();
        for (i = 0; i < 32; i++) if (o[i]) IUnknown_Release(o[i]);
    }
    printf("場面 %d 回 %lu ms\n", scenes, GetTickCount() - t0); va_print("scenes", list);
    while (n--) IUnknown_Release(t[n]);
    show(); show(); va_print("released", list);
    if (d9) IDirect3DDevice9_Release(d9); else { IDXGISwapChain_Release(sc); ID3D11DeviceContext_Release(ctx); ID3D11Device_Release(d11); }
    va_print("nodevice", 0);
    printf("終わり 失敗 %d\n", fails); return 0;
}
