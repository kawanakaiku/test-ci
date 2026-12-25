/* keep <9|11>   写しが番地に残る量と、D3D11 の動的バッファーの写しの始まり方ごとの中身の一致。
 * 9: 2048x2048 (16MB) を 16 枚同時に Lock → 全部 Unlock した後に残る量と、1 枚を Lock し続ける速さ。
 * 11: 1MB × 300 個を作るだけ・全部を 1 回ずつ Map した後の量、始まり方 6 通りの中身。 */
#define COBJMACROS
#define INITGUID
#include "va.h"
#include <d3d9.h>
#include <d3d11.h>
#include <string.h>
#include <stdlib.h>
static ID3D11Device *d; static ID3D11DeviceContext *c; static int bad;
static SIZE_T used(void) { struct va v = va_walk(0); return (v.image + v.mapped + v.priv_c + v.priv_r) >> 20; }
static ID3D11Buffer *mk(UINT n, const void *init) { D3D11_BUFFER_DESC s = { n, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE }; D3D11_SUBRESOURCE_DATA i = { init }; ID3D11Buffer *b = NULL; if (FAILED(ID3D11Device_CreateBuffer(d, &s, init ? &i : NULL, &b))) { bad++; printf("CreateBuffer が失敗\n"); } return b; }
static void put(ID3D11Buffer *b, D3D11_MAP t, UINT o, UINT n, int v) { D3D11_MAPPED_SUBRESOURCE m; HRESULT hr = ID3D11DeviceContext_Map(c, (ID3D11Resource *)b, 0, t, 0, &m); if (FAILED(hr)) { bad++; printf("Map %d が失敗 %08lx\n", t, hr); return; } if ((ULONG_PTR)m.pData & 15) { bad++; printf("16 バイトにそろっていない %p\n", m.pData); } memset((BYTE *)m.pData + o, v, n); ID3D11DeviceContext_Unmap(c, (ID3D11Resource *)b, 0); }
static void want(const char *what, ID3D11Buffer *b, UINT n, UINT o, UINT k, int v)
{
    D3D11_BUFFER_DESC s = { n, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ }; ID3D11Buffer *r; D3D11_MAPPED_SUBRESOURCE m; UINT i;
    ID3D11Device_CreateBuffer(d, &s, NULL, &r); ID3D11DeviceContext_CopyResource(c, (ID3D11Resource *)r, (ID3D11Resource *)b);
    if (FAILED(ID3D11DeviceContext_Map(c, (ID3D11Resource *)r, 0, D3D11_MAP_READ, 0, &m))) { bad++; printf("%s: READ が失敗\n", what); return; }
    for (i = o; i < o + k; i++) if (((BYTE *)m.pData)[i] != (BYTE)v) { bad++; printf("%s: %u バイト目 %02x、%02x のはず\n", what, i, ((BYTE *)m.pData)[i], (BYTE)v); break; }
    ID3D11DeviceContext_Unmap(c, (ID3D11Resource *)r, 0); ID3D11Buffer_Release(r);
}
static void order(UINT n)
{
    BYTE *z = malloc(n); ID3D11Buffer *b; D3D11_BOX x = { n / 4, 0, 0, n / 2, 1, 1 }; ID3D11DeviceContext *df; ID3D11CommandList *l; ID3D11DeviceContext *im = c;
    memset(z, 0x11, n);
    b = mk(n, z); put(b, D3D11_MAP_WRITE_NO_OVERWRITE, 0, n / 4, 0x22); want("初期値 + NO_OVERWRITE", b, n, 0, n / 4, 0x22); want("初期値 + NO_OVERWRITE 残り", b, n, n / 4, n - n / 4, 0x11);
    put(b, D3D11_MAP_WRITE_DISCARD, 0, n, 0x33); put(b, D3D11_MAP_WRITE_NO_OVERWRITE, n / 2, n / 4, 0x44); want("DISCARD の後", b, n, 0, n / 2, 0x33); want("NO_OVERWRITE の後", b, n, n / 2, n / 4, 0x44); want("その後ろ", b, n, n / 4 * 3, n / 4, 0x33); ID3D11Buffer_Release(b);
    b = mk(n, NULL); put(b, D3D11_MAP_WRITE_NO_OVERWRITE, 0, n / 2, 0x55); put(b, D3D11_MAP_WRITE_NO_OVERWRITE, n / 2, n / 2, 0x66); want("初期値なし 前", b, n, 0, n / 2, 0x55); want("初期値なし 後", b, n, n / 2, n / 2, 0x66); ID3D11Buffer_Release(b);
    b = mk(n, NULL); put(b, D3D11_MAP_WRITE_DISCARD, 0, n, 0x77); put(b, D3D11_MAP_WRITE_DISCARD, 0, n, 0x78); put(b, D3D11_MAP_WRITE_NO_OVERWRITE, 0, 16, 0x79); want("DISCARD 2 回", b, n, 16, n - 16, 0x78); ID3D11Buffer_Release(b);
    /* 遅延コンテキストで書いた後、直のコンテキストで足す */
    b = mk(n, z); ID3D11Device_CreateDeferredContext(d, 0, &df); c = df; put(b, D3D11_MAP_WRITE_DISCARD, 0, n, 0x88); ID3D11DeviceContext_FinishCommandList(df, FALSE, &l); c = im;
    ID3D11DeviceContext_ExecuteCommandList(c, l, FALSE); put(b, D3D11_MAP_WRITE_NO_OVERWRITE, 0, n / 4, 0x99); want("遅延 残り", b, n, n / 4, n - n / 4, 0x88); want("遅延 後", b, n, 0, n / 4, 0x99); ID3D11CommandList_Release(l); ID3D11DeviceContext_Release(df); ID3D11Buffer_Release(b);
    (void)x; free(z);
}
int main(int argc, char **argv)
{
    int i; DWORD t; LARGE_INTEGER f, a, e; HRESULT hr; QueryPerformanceFrequency(&f); setvbuf(stdout, NULL, _IONBF, 0);
    if (argc > 1 && atoi(argv[1]) == 9)
    {
        HWND w = CreateWindowA("static", "keep", WS_OVERLAPPEDWINDOW, 0, 0, 640, 480, NULL, NULL, NULL, NULL); IDirect3D9 *o = Direct3DCreate9(D3D_SDK_VERSION); IDirect3DDevice9 *v; IDirect3DTexture9 *x[16]; D3DLOCKED_RECT r;
        D3DPRESENT_PARAMETERS pp = { 640, 480, D3DFMT_X8R8G8B8, 1, 0, 0, D3DSWAPEFFECT_DISCARD, w, TRUE, FALSE, 0, 0, 0, D3DPRESENT_INTERVAL_IMMEDIATE }; int k, s;
        if (FAILED(hr = IDirect3D9_CreateDevice(o, 0, D3DDEVTYPE_HAL, w, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &v))) { printf("装置 %08lx\n", hr); return 1; }
        printf("装置の後 %lu MB\n", (ULONG)used());
        for (i = 0; i < 16; i++) IDirect3DDevice9_CreateTexture(v, 2048, 2048, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &x[i], NULL);
        for (i = 0; i < 16; i++) { if (FAILED(hr = IDirect3DTexture9_LockRect(x[i], 0, &r, NULL, 0))) printf("Lock %d %08lx\n", i, hr); else memset(r.pBits, i, 4096); }
        printf("16 枚を開いた間 %lu MB\n", (ULONG)used());
        for (i = 0; i < 16; i++) IDirect3DTexture9_UnlockRect(x[i], 0);
        printf("全部閉じた後 %lu MB\n", (ULONG)used());
        for (i = 0; i < 16; i++) { IDirect3DTexture9_LockRect(x[i], 0, &r, NULL, D3DLOCK_READONLY); if (((BYTE *)r.pBits)[4095] != i) { bad++; printf("中身 %d\n", i); } IDirect3DTexture9_UnlockRect(x[i], 0); IDirect3DTexture9_Release(x[i]); }
        for (s = 256; s <= 4096; s *= 2)
        {
            IDirect3DDevice9_CreateTexture(v, s, s, 1, D3DUSAGE_DYNAMIC, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &x[0], NULL);
            for (t = GetTickCount(), k = 0, QueryPerformanceCounter(&a); GetTickCount() - t < 1500; k++) { IDirect3DTexture9_LockRect(x[0], 0, &r, NULL, D3DLOCK_DISCARD); memset(r.pBits, k, s * s * 4); IDirect3DTexture9_UnlockRect(x[0], 0); }
            QueryPerformanceCounter(&e); printf("DISCARD %4d 四方 %8.1f us/回\n", s, (e.QuadPart - a.QuadPart) * 1e6 / f.QuadPart / k); IDirect3DTexture9_Release(x[0]);
        }
        printf("最後 %lu MB\n", (ULONG)used());
    }
    else
    {
        static const D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0; static ID3D11Buffer *b[300]; int k; UINT s;
        if (FAILED(hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &fl, 1, D3D11_SDK_VERSION, &d, NULL, &c))) { printf("装置 %08lx\n", hr); return 1; }
        order(4096); order(65536); order(1 << 20); order(5 << 20);
        printf("装置の後 %lu MB\n", (ULONG)used());
        for (i = 0; i < 300; i++) b[i] = mk(1 << 20, NULL);
        printf("1MB を 300 個作った後 %lu MB\n", (ULONG)used());
        for (i = 0; i < 300; i++) put(b[i], D3D11_MAP_WRITE_DISCARD, 0, 1 << 20, i);
        printf("全部を 1 回 Map した後 %lu MB\n", (ULONG)used());
        for (i = 0; i < 300; i++) put(b[i], D3D11_MAP_WRITE_NO_OVERWRITE, 0, 65536, i + 1);
        for (i = 0; i < 300; i += 23) { want("300 個 前", b[i], 1 << 20, 0, 65536, i + 1); want("300 個 後", b[i], 1 << 20, 65536, (1 << 20) - 65536, i); }
        order(1 << 20);   /* 上限を超えた後 */
        for (k = 0; k < 2; k++) for (s = 1 << 16; s <= 1 << 20; s <<= 2)   /* 上限を超えた後と、放した後の速さ */
        {
            ID3D11Buffer *q; int n;
            if (k) for (i = 0; i < 300; i++) if (b[i]) { ID3D11Buffer_Release(b[i]); b[i] = NULL; }
            q = mk(s, NULL); for (t = GetTickCount(), n = 0, QueryPerformanceCounter(&a); GetTickCount() - t < 1200; n++) { put(q, n % 8 ? D3D11_MAP_WRITE_NO_OVERWRITE : D3D11_MAP_WRITE_DISCARD, n % 8 * (s / 8), s / 8, n); }
            QueryPerformanceCounter(&e); printf("%s %4u KB の 1/8 ずつ %8.1f us/回\n", k ? "写しあり" : "上限の後", s >> 10, (e.QuadPart - a.QuadPart) * 1e6 / f.QuadPart / n); ID3D11Buffer_Release(q);
        }
    }
    printf("終わり 誤り %d\n", bad); return 0;
}
