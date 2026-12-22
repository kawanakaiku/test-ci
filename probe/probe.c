/* sanfuzzchk: sanfuzz の修正が断る・捨てる呼び出しを、本物の Windows (WARP の D3D11 と D3D9) に渡して結果を出す。
 * x86_64-w64-mingw32-clang -O1 probe.c -o probe.exe -ld3d11 -ld3d9 -ld3dcompiler_47 -ldxguid -luuid -lgdi32 -luser32 */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <d3d9.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <string.h>

static const char *sect;
static int want(const char *n) { return !strcmp(sect, n); }
static ID3D11Device *dev;
static ID3D11DeviceContext *ctx;

static const char hlsl[] =
"struct V { float4 p : SV_Position; };\n"
"V vs(uint i : SV_VertexID) { V o; o.p = float4(i == 1 ? 3 : -1, i == 2 ? 3 : -1, 0.5, 1); return o; }\n"
"float4 ps() : SV_Target { return float4(0, 1, 0, 1); }\n"
"struct C { float e[3] : SV_TessFactor; float i : SV_InsideTessFactor; };\n"
"C pc() { C o; o.e[0] = o.e[1] = o.e[2] = o.i = 1; return o; }\n"
"[domain(\"tri\")][partitioning(\"integer\")][outputtopology(\"triangle_cw\")][outputcontrolpoints(3)][patchconstantfunc(\"pc\")]\n"
"V hs(InputPatch<V, 3> p, uint i : SV_OutputControlPointID) { return p[i]; }\n"
"[domain(\"tri\")] V ds(C c, float3 w : SV_DomainLocation, const OutputPatch<V, 3> p)\n"
"{ V o; o.p = p[0].p * w.x + p[1].p * w.y + p[2].p * w.z; return o; }\n"
"RWByteAddressBuffer u : register(u0);\n"
"[numthreads(1,1,1)] void cs() { uint d; u.InterlockedAdd(0, 1, d); }\n";

static ID3DBlob *comp(const char *entry, const char *target)
{
    ID3DBlob *b = NULL, *e = NULL;
    HRESULT hr = D3DCompile(hlsl, sizeof(hlsl) - 1, NULL, NULL, NULL, entry, target, 0, 0, &b, &e);
    if (FAILED(hr)) printf("compile %s %08lx %s\n", entry, hr, e ? (char *)ID3D10Blob_GetBufferPointer(e) : "");
    return b;
}

static ID3D11Texture2D *tex2d(UINT w, UINT h, UINT mips, UINT layers, UINT samples, DXGI_FORMAT f, UINT bind, UINT misc, HRESULT *hr)
{
    D3D11_TEXTURE2D_DESC d = { w, h, mips, layers, f, { samples, 0 }, D3D11_USAGE_DEFAULT, bind, 0, misc };
    ID3D11Texture2D *t = NULL;
    *hr = ID3D11Device_CreateTexture2D(dev, &d, NULL, &t);
    return t;
}

static void readback(ID3D11Texture2D *t, UINT sub, void *out, UINT bytes)
{
    D3D11_TEXTURE2D_DESC d;
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11Texture2D *s = NULL;
    ID3D11Texture2D_GetDesc(t, &d);
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.MiscFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    memset(out, 0xee, bytes);
    if (FAILED(ID3D11Device_CreateTexture2D(dev, &d, NULL, &s))) return;
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)s, (ID3D11Resource *)t);
    if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)s, sub, D3D11_MAP_READ, 0, &m))) {
        memcpy(out, m.pData, bytes);
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)s, sub);
    }
    ID3D11Texture2D_Release(s);
}

static void d3d11(void)
{
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0, got;
    HRESULT hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, &fl, 1, D3D11_SDK_VERSION, &dev, &got, &ctx);
    printf("D3D11CreateDevice WARP %08lx\n", hr);
    if (FAILED(hr)) return;

    if (want("msaa")) {
    static const struct { UINT mips, layers, samples, misc; const char *n; } ms[] = {
        { 1, 1, 4, 0, "2D 4x mips1" }, { 0, 1, 4, 0, "2D 4x mips0" }, { 2, 1, 4, 0, "2D 4x mips2" },
        { 1, 6, 4, 0, "2Darray6 4x mips1" }, { 0, 6, 4, 0, "2Darray6 4x mips0" },
        { 1, 6, 4, D3D11_RESOURCE_MISC_TEXTURECUBE, "cube 4x mips1" }, { 0, 1, 1, 0, "2D 1x mips0" } };
    for (UINT i = 0; i < ARRAYSIZE(ms); i++) {
        D3D11_TEXTURE2D_DESC d = {0};
        ID3D11Texture2D *t = tex2d(64, 64, ms[i].mips, ms[i].layers, ms[i].samples, DXGI_FORMAT_R8G8B8A8_UNORM,
                                   D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, ms[i].misc, &hr);
        if (t) { ID3D11Texture2D_GetDesc(t, &d); ID3D11Texture2D_Release(t); }
        printf("msaa %-20s hr=%08lx GetDesc.MipLevels=%u\n", ms[i].n, hr, d.MipLevels);
    }

    }
    /* UpdateSubresource: BC1 の 8x8 (4 段)。段 2 は 2x2、段 3 は 1x1 */
    if (want("update")) {
    static const struct { UINT sub, r, b; } up[] = { { 2, 4, 4 }, { 2, 2, 2 }, { 3, 4, 4 }, { 3, 1, 1 }, { 1, 4, 4 }, { 0, 8, 8 } };
    for (UINT i = 0; i < ARRAYSIZE(up); i++) {
        ID3D11Texture2D *t = tex2d(8, 8, 4, 1, 1, DXGI_FORMAT_BC1_UNORM, D3D11_BIND_SHADER_RESOURCE, 0, &hr);
        BYTE src[256], out[8];
        D3D11_BOX b = { 0, 0, 0, up[i].r, up[i].b, 1 };
        memset(src, 0x5a, sizeof(src));
        ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)t, up[i].sub, &b, src, 64, 0);
        readback(t, up[i].sub, out, 8);
        printf("update BC1 mip%u box %ux%u -> first=%02x last=%02x\n", up[i].sub, up[i].r, up[i].b, out[0], out[7]);
        ID3D11Texture2D_Release(t);
    }
    {
        ID3D11Texture2D *t = tex2d(16, 16, 1, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, 0, &hr);
        static BYTE src[64 * 64 * 4]; BYTE out[64];
        D3D11_BOX b = { 0, 0, 0, 20, 16, 1 };
        memset(src, 0x5a, sizeof(src));
        ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)t, 0, &b, src, 256, 0);
        readback(t, 0, out, 64);
        printf("update RGBA 16x16 box 20x16 -> first=%02x last=%02x\n", out[0], out[63]);
        ID3D11Texture2D_Release(t);
    }

    }
    /* 頂点の形式 */
    if (want("layout")) {
    ID3DBlob *vsl; {
        static const char v2[] = "float4 main(float4 p : P) : SV_Position { return p; }";
        D3DCompile(v2, sizeof(v2) - 1, NULL, NULL, NULL, "main", "vs_5_0", 0, 0, &vsl, NULL);
    }
    static const DXGI_FORMAT lf[] = { DXGI_FORMAT_R32G32B32A32_FLOAT, DXGI_FORMAT_BC1_UNORM, DXGI_FORMAT_BC7_UNORM, DXGI_FORMAT_R8G8_B8G8_UNORM, DXGI_FORMAT_G8R8_G8B8_UNORM };
    for (UINT i = 0; i < ARRAYSIZE(lf); i++) {
        D3D11_INPUT_ELEMENT_DESC e = { "P", 0, lf[i], 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 };
        ID3D11InputLayout *l = NULL;
        hr = ID3D11Device_CreateInputLayout(dev, &e, 1, ID3D10Blob_GetBufferPointer(vsl), ID3D10Blob_GetBufferSize(vsl), &l);
        printf("layout format %u hr=%08lx\n", lf[i], hr);
    }

    }
    /* 描画対象・UAV の形式 */
    if (want("view")) {
    static const struct { DXGI_FORMAT tex, view; const char *n; } vf[] = {
        { DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_R32_FLOAT, "R32T as R32F" }, { DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_D32_FLOAT, "R32T as D32" },
        { DXGI_FORMAT_R16_TYPELESS, DXGI_FORMAT_D16_UNORM, "R16T as D16" }, { DXGI_FORMAT_R16_TYPELESS, DXGI_FORMAT_R16_UNORM, "R16T as R16" } };
    for (UINT i = 0; i < ARRAYSIZE(vf); i++) for (UINT k = 0; k < 2; k++) {
        ID3D11Texture2D *t = tex2d(16, 16, 1, 1, 1, vf[i].tex, k ? D3D11_BIND_UNORDERED_ACCESS : D3D11_BIND_RENDER_TARGET, 0, &hr);
        ID3D11View *v = NULL;
        if (!t) { printf("view %s %s texture hr=%08lx\n", k ? "uav" : "rtv", vf[i].n, hr); continue; }
        if (k) {
            D3D11_UNORDERED_ACCESS_VIEW_DESC d = { .Format = vf[i].view, .ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D };
            hr = ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)t, &d, (ID3D11UnorderedAccessView **)&v);
        } else {
            D3D11_RENDER_TARGET_VIEW_DESC d = { .Format = vf[i].view, .ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D };
            hr = ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t, &d, (ID3D11RenderTargetView **)&v);
        }
        printf("view %s %s hr=%08lx\n", k ? "uav" : "rtv", vf[i].n, hr);
    }

    }
    /* HS・DS の片方だけの描画。緑が出れば描いている */
    ID3DBlob *b;
    ID3D11VertexShader *vs; ID3D11PixelShader *ps; ID3D11HullShader *hs; ID3D11DomainShader *ds; ID3D11ComputeShader *cs;
    b = comp("vs", "vs_5_0"); ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &vs);
    b = comp("ps", "ps_5_0"); ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps);
    b = comp("hs", "hs_5_0"); ID3D11Device_CreateHullShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &hs);
    b = comp("ds", "ds_5_0"); ID3D11Device_CreateDomainShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ds);
    b = comp("cs", "cs_5_0"); ID3D11Device_CreateComputeShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &cs);
    D3D11_RASTERIZER_DESC rd = { .FillMode = D3D11_FILL_SOLID, .CullMode = D3D11_CULL_NONE, .DepthClipEnable = TRUE };
    ID3D11RasterizerState *rs;
    ID3D11Device_CreateRasterizerState(dev, &rd, &rs);
    static const struct { int h, d; D3D11_PRIMITIVE_TOPOLOGY t; const char *n; } tc[] = {
        { 0, 0, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, "none trilist" }, { 1, 1, D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST, "hs+ds patch3" },
        { 1, 0, D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST, "hs only patch3" }, { 0, 1, D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST, "ds only patch3" },
        { 0, 1, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, "ds only trilist" }, { 1, 0, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, "hs only trilist" },
        { 0, 0, D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST, "none patch3" } };
    if (!strncmp(sect, "tess", 4)) for (UINT i = 0; i < ARRAYSIZE(tc); i++) {
        if (sect[4] && (UINT)(sect[4] - '0') != i) continue; /* tess0…: デバイスを失う組があるので 1 つずつ */
        ID3D11Texture2D *t = tex2d(16, 16, 1, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET, 0, &hr);
        ID3D11RenderTargetView *rv;
        float red[4] = { 1, 0, 0, 1 }; BYTE px[4];
        D3D11_VIEWPORT vp = { 0, 0, 16, 16, 0, 1 };
        ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t, NULL, &rv);
        ID3D11DeviceContext_ClearRenderTargetView(ctx, rv, red);
        ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rv, NULL);
        ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
        ID3D11DeviceContext_RSSetState(ctx, rs);
        ID3D11DeviceContext_VSSetShader(ctx, vs, NULL, 0);
        ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
        ID3D11DeviceContext_HSSetShader(ctx, tc[i].h ? hs : NULL, NULL, 0);
        ID3D11DeviceContext_DSSetShader(ctx, tc[i].d ? ds : NULL, NULL, 0);
        ID3D11DeviceContext_IASetPrimitiveTopology(ctx, tc[i].t);
        ID3D11DeviceContext_Draw(ctx, 3, 0);
        readback(t, 0, px, 4);
        printf("tess %-16s pixel=%02x%02x%02x%02x removed=%08lx\n", tc[i].n, px[0], px[1], px[2], px[3], ID3D11Device_GetDeviceRemovedReason(dev));
    }

    /* Dispatch の上限 */
    static const UINT dn[][3] = { { 65535, 1, 1 }, { 65536, 1, 1 }, { 1, 65536, 1 }, { 1, 1, 65536 }, { 70000, 1, 1 } };
    if (want("dispatch")) for (UINT i = 0; i < ARRAYSIZE(dn); i++) {
        D3D11_BUFFER_DESC bd = { 16, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0 };
        D3D11_UNORDERED_ACCESS_VIEW_DESC ud = { .Format = DXGI_FORMAT_R32_TYPELESS, .ViewDimension = D3D11_UAV_DIMENSION_BUFFER };
        ID3D11Buffer *u, *s; ID3D11UnorderedAccessView *uv; UINT z[4] = {0}; D3D11_MAPPED_SUBRESOURCE m;
        ud.Buffer.NumElements = 4; ud.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
        ID3D11Device_CreateBuffer(dev, &bd, NULL, &u);
        bd.Usage = D3D11_USAGE_STAGING; bd.BindFlags = 0; bd.MiscFlags = 0; bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ID3D11Device_CreateBuffer(dev, &bd, NULL, &s);
        ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)u, &ud, &uv);
        ID3D11DeviceContext_ClearUnorderedAccessViewUint(ctx, uv, z);
        ID3D11DeviceContext_CSSetShader(ctx, cs, NULL, 0);
        ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &uv, NULL);
        ID3D11DeviceContext_Dispatch(ctx, dn[i][0], dn[i][1], dn[i][2]);
        ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)s, (ID3D11Resource *)u);
        if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)s, 0, D3D11_MAP_READ, 0, &m)))
            printf("dispatch %u,%u,%u -> count=%u\n", dn[i][0], dn[i][1], dn[i][2], *(UINT *)m.pData);
    }
    fflush(stdout);
}

static void d3d9(void)
{
    HWND w = CreateWindowA("static", "probe", WS_OVERLAPPEDWINDOW, 0, 0, 128, 128, NULL, NULL, NULL, NULL);
    IDirect3D9 *d = Direct3DCreate9(D3D_SDK_VERSION);
    D3DADAPTER_IDENTIFIER9 id = {0};
    D3DPRESENT_PARAMETERS pp = { .Windowed = TRUE, .SwapEffect = D3DSWAPEFFECT_DISCARD, .BackBufferFormat = D3DFMT_X8R8G8B8, .BackBufferWidth = 64, .BackBufferHeight = 64, .hDeviceWindow = w };
    IDirect3DDevice9 *v = NULL;
    HRESULT hr = IDirect3D9_CreateDevice(d, 0, D3DDEVTYPE_HAL, w, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &v);
    IDirect3D9_GetAdapterIdentifier(d, 0, 0, &id);
    printf("D3D9 CreateDevice %08lx (%s)\n", hr, id.Description);
    if (FAILED(hr)) return;
    if (want("levels")) for (int pool = 0; pool < 3; pool++) {
        static const UINT lv[] = { 0, 7, 8, 100 };
        for (UINT i = 0; i < 4; i++) {
            IDirect3DTexture9 *t = NULL; IDirect3DCubeTexture9 *c = NULL; IDirect3DVolumeTexture9 *o = NULL;
            hr = IDirect3DDevice9_CreateTexture(v, 64, 64, lv[i], 0, D3DFMT_A8R8G8B8, pool, &t, NULL);
            HRESULT hc = IDirect3DDevice9_CreateCubeTexture(v, 64, lv[i], 0, D3DFMT_A8R8G8B8, pool, &c, NULL);
            HRESULT ho = IDirect3DDevice9_CreateVolumeTexture(v, 64, 64, 64, lv[i], 0, D3DFMT_A8R8G8B8, pool, &o, NULL);
            printf("levels pool%d L=%u 2d=%08lx/%lu cube=%08lx/%lu vol=%08lx/%lu\n", pool, lv[i], hr, t ? IDirect3DTexture9_GetLevelCount(t) : 0,
                   hc, c ? IDirect3DCubeTexture9_GetLevelCount(c) : 0, ho, o ? IDirect3DVolumeTexture9_GetLevelCount(o) : 0);
        }
    }
    IDirect3DSurface9 *rt = NULL, *op = NULL, *sys = NULL;
    IDirect3DDevice9_CreateRenderTarget(v, 32, 32, D3DFMT_A8R8G8B8, 0, 0, FALSE, &rt, NULL);
    IDirect3DDevice9_CreateOffscreenPlainSurface(v, 32, 32, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &op, NULL);
    IDirect3DDevice9_CreateOffscreenPlainSurface(v, 32, 32, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, NULL);
    static const RECT rc[] = { { 0, 0, 32, 32 }, { 0, 0, 33, 32 }, { 16, 16, 64, 64 }, { -4, 0, 16, 16 }, { 16, 16, 8, 8 }, { 8, 8, 8, 8 }, { 40, 40, 50, 50 } };
    if (want("fill")) for (UINT i = 0; i < ARRAYSIZE(rc); i++) {
        HRESULT h2; D3DLOCKED_RECT l; DWORD px = 0;
        IDirect3DDevice9_ColorFill(v, rt, NULL, 0xff000000);
        hr = IDirect3DDevice9_ColorFill(v, rt, &rc[i], 0xff00ff00);
        h2 = IDirect3DDevice9_ColorFill(v, op, &rc[i], 0xff00ff00);
        IDirect3DDevice9_GetRenderTargetData(v, rt, sys);
        if (SUCCEEDED(IDirect3DSurface9_LockRect(sys, &l, NULL, D3DLOCK_READONLY))) { px = ((DWORD *)((BYTE *)l.pBits + 20 * l.Pitch))[20]; IDirect3DSurface9_UnlockRect(sys); }
        printf("colorfill (%ld,%ld,%ld,%ld) rt=%08lx plain=%08lx px(20,20)=%08lx\n", rc[i].left, rc[i].top, rc[i].right, rc[i].bottom, hr, h2, px);
    }
    if (want("lock")) for (int pool = 0; pool < 3; pool++) {
        static const UINT off[] = { 0, 64, 1024, 1025, 4096 };
        IDirect3DVertexBuffer9 *vb = NULL;
        IDirect3DDevice9_CreateVertexBuffer(v, 1024, 0, 0, pool, &vb, NULL);
        char *base = NULL;
        IDirect3DVertexBuffer9_Lock(vb, 0, 0, (void **)&base, 0); IDirect3DVertexBuffer9_Unlock(vb);
        for (UINT i = 0; i < 5; i++) for (UINT s = 0; s < 2; s++) {
            void *p = NULL;
            hr = IDirect3DVertexBuffer9_Lock(vb, off[i], s ? 64 : 0, &p, 0);
            printf("lock pool%d off=%u size=%u hr=%08lx p-base=%ld\n", pool, off[i], s ? 64 : 0, hr, p ? (long)((char *)p - base) : -1L);
            if (SUCCEEDED(hr)) IDirect3DVertexBuffer9_Unlock(vb);
        }
    }
    static const DWORD st[] = { 0, 1, 13, 14, 100 };
    if (want("samp")) for (UINT i = 0; i < 5; i++) {
        DWORD val = 0x1234;
        HRESULT h2 = IDirect3DDevice9_GetSamplerState(v, 0, st[i], &val);
        hr = IDirect3DDevice9_SetSamplerState(v, 0, st[i], 1);
        printf("samplerstate %lu set=%08lx get=%08lx val=%lx\n", st[i], hr, h2, val);
    }
    float vtx[3][4] = { { 0, 0, 0.5f, 1 }, { 60, 0, 0.5f, 1 }, { 0, 60, 0.5f, 1 } };
    WORD ix[3] = { 0, 1, 2 };
    IDirect3DDevice9_SetFVF(v, D3DFVF_XYZRHW);
    IDirect3DDevice9_BeginScene(v);
    if (want("prim")) for (int p = 0; p < 8; p++) {
        hr = IDirect3DDevice9_DrawPrimitiveUP(v, p, 1, vtx, 16);
        HRESULT h2 = IDirect3DDevice9_DrawIndexedPrimitiveUP(v, p, 0, 3, 1, ix, D3DFMT_INDEX16, vtx, 16);
        IDirect3DVertexBuffer9 *vb = NULL; IDirect3DIndexBuffer9 *ib = NULL; void *m;
        IDirect3DDevice9_CreateVertexBuffer(v, 4096, 0, D3DFVF_XYZRHW, D3DPOOL_MANAGED, &vb, NULL);
        IDirect3DDevice9_CreateIndexBuffer(v, 4096, 0, D3DFMT_INDEX16, D3DPOOL_MANAGED, &ib, NULL);
        IDirect3DVertexBuffer9_Lock(vb, 0, 0, &m, 0); memset(m, 0, 4096); IDirect3DVertexBuffer9_Unlock(vb);
        IDirect3DIndexBuffer9_Lock(ib, 0, 0, &m, 0); memset(m, 0, 4096); IDirect3DIndexBuffer9_Unlock(ib);
        IDirect3DDevice9_SetStreamSource(v, 0, vb, 0, 16); IDirect3DDevice9_SetIndices(v, ib);
        HRESULT h3 = IDirect3DDevice9_DrawPrimitive(v, p, 0, 1), h4 = IDirect3DDevice9_DrawIndexedPrimitive(v, p, 0, 0, 3, 0, 1);
        printf("primtype %d up=%08lx indexedup=%08lx draw=%08lx drawindexed=%08lx\n", p, hr, h2, h3, h4);
    }
    IDirect3DDevice9_EndScene(v);
    /* Clear: 面の外・負の矩形。中心の画素と (0,0) を見る */
    static const D3DRECT cr[] = { { -8, -8, 8, 8 }, { 100, 100, 200, 200 }, { 24, 24, 100, 100 }, { 16, 16, 8, 8 } };
    IDirect3DDevice9_SetRenderTarget(v, 0, rt);
    if (want("clear")) for (UINT i = 0; i < 4; i++) {
        D3DLOCKED_RECT l; DWORD a = 0, b = 0;
        IDirect3DDevice9_ColorFill(v, rt, NULL, 0xff000000);
        hr = IDirect3DDevice9_Clear(v, 1, &cr[i], D3DCLEAR_TARGET, 0xff00ff00, 0, 0);
        IDirect3DDevice9_GetRenderTargetData(v, rt, sys);
        if (SUCCEEDED(IDirect3DSurface9_LockRect(sys, &l, NULL, D3DLOCK_READONLY))) { a = *(DWORD *)l.pBits; b = ((DWORD *)((BYTE *)l.pBits + 30 * l.Pitch))[30]; IDirect3DSurface9_UnlockRect(sys); }
        printf("clear (%ld,%ld,%ld,%ld) hr=%08lx px(0,0)=%08lx px(30,30)=%08lx\n", cr[i].x1, cr[i].y1, cr[i].x2, cr[i].y2, hr, a, b);
    }
    /* UpdateTexture 5x5x3 -> 6x6x3 と 4x4x3 -> 4x4x3 */
    static const UINT ut[][2] = { { 5, 6 }, { 5, 5 }, { 4, 8 }, { 8, 4 } };
    if (want("updatetex")) for (UINT i = 0; i < 4; i++) {
        IDirect3DTexture9 *s = NULL, *t = NULL;
        IDirect3DDevice9_CreateTexture(v, ut[i][0], ut[i][0], 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &s, NULL);
        IDirect3DDevice9_CreateTexture(v, ut[i][1], ut[i][1], 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &t, NULL);
        hr = IDirect3DDevice9_UpdateTexture(v, (IDirect3DBaseTexture9 *)s, (IDirect3DBaseTexture9 *)t);
        printf("updatetexture %u -> %u hr=%08lx\n", ut[i][0], ut[i][1], hr);
    }
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc < 3) return 2;
    sect = argv[2];
    if (!strcmp(argv[1], "9")) d3d9(); else d3d11();
    printf("done %s\n", sect);
    ExitProcess(0);
}
