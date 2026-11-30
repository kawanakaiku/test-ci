/* D3D9 の裏方。--dll で道を選ぶ:
 *   (空)   OS の d3d9.dll の Direct3DCreate9
 *   9on12  OS の d3d9.dll の Direct3DCreate9On12 に WARP の D3D12 デバイスを渡す
 *   <path> その d3d9.dll (DXVK) の Direct3DCreate9
 * D3D9 は画素の中心が整数の位置なので、頂点を半画素ずらして D3D10 以降と同じ画にする。 */
#define COBJMACROS
#define CINTERFACE
#define WIDL_C_INLINE_WRAPPERS
#include "bench.h"
#include <d3d9.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <math.h>
#include <string.h>

ID3DBlob *compile_hlsl(const char *src, const char *entry, const char *profile);
void warp_module_info(char *out, size_t size);

static const char hlsl9[] =
    "float4 rect : register(c0); float4 misc : register(c1);\n"
    "struct V { float4 pos : POSITION; float2 uv : TEXCOORD0; };\n"
    "V vs(float2 c : POSITION) { V o; o.uv = float2(c.x, misc.x > 0.5 ? 1 - c.y : c.y);\n"
    "  float2 p = rect.xy + c * rect.zw; o.pos = float4(p.x - misc.y, p.y + misc.z, 0.5, 1); return o; }\n"
    "sampler2D tex : register(s0); float4 tint : register(c0); float4 uvoff : register(c1);\n"
    "float4 ps(float2 uv : TEXCOORD0) : COLOR { return tex2D(tex, uv + uvoff.xy) * tint; }\n";

typedef struct { BOOL Enable9On12; IUnknown *pD3D12Device; IUnknown *ppD3D12Queues[2]; UINT NumQueues; UINT NodeMask; } args9on12;
typedef IDirect3D9 *(WINAPI *create9_t)(UINT);
typedef IDirect3D9 *(WINAPI *create9on12_t)(UINT, args9on12 *, UINT);

static IDirect3DDevice9 *dev;
static IDirect3DTexture9 *tex[MAX_TARGETS], *sprite;
static IDirect3DSurface9 *surf[MAX_TARGETS], *depth;
static IDirect3DQuery9 *event;
static float vp_w = W, vp_h = H;

#define HR(call) do { HRESULT hr_ = (call); if (FAILED(hr_)) fail("%s = %#lx", #call, hr_); } while (0)

static D3DCOLOR color(const float *c)
{
    return D3DCOLOR_ARGB(lroundf(c[3] * 255), lroundf(c[0] * 255), lroundf(c[1] * 255), lroundf(c[2] * 255));
}

static void bind_target(int t)
{
    HR(IDirect3DDevice9_SetTexture(dev, 0, NULL));
    HR(IDirect3DDevice9_SetRenderTarget(dev, 0, surf[t]));
    HR(IDirect3DDevice9_SetDepthStencilSurface(dev, wl.targets[t].depth ? depth : NULL));
}

static void run(const struct op *ops, int n)
{
    int st = -1;
    for (int i = 0; i < n; i++) {
        const struct op *o = &ops[i];
        if (o->kind == OP_BEGIN) {
            bind_target(o->target);
            st = -1;
        } else if (o->kind == OP_VIEWPORT) {
            D3DVIEWPORT9 v = {(DWORD)o->rect[0], (DWORD)o->rect[1], (DWORD)o->rect[2], (DWORD)o->rect[3], 0, 1};
            vp_w = (float)o->rect[2];
            vp_h = (float)o->rect[3];
            HR(IDirect3DDevice9_SetViewport(dev, &v));
        } else if (o->kind == OP_CLEAR) {
            D3DRECT r = {o->rect[0], o->rect[1], o->rect[0] + o->rect[2], o->rect[1] + o->rect[3]};
            DWORD flags = (o->clear_color ? D3DCLEAR_TARGET : 0) | (o->clear_depth ? D3DCLEAR_ZBUFFER : 0);
            HR(IDirect3DDevice9_Clear(dev, o->rect[2] ? 1 : 0, o->rect[2] ? &r : NULL, flags, color(o->color), 1.0f, 0));
        } else if (o->kind == OP_DRAW) {
            if (st != o->state) {
                IDirect3DDevice9_SetRenderState(dev, D3DRS_ZENABLE, o->state != ST_NODEPTH);
                IDirect3DDevice9_SetRenderState(dev, D3DRS_ZWRITEENABLE, o->state == ST_DEPTH_WRITE);
                IDirect3DDevice9_SetRenderState(dev, D3DRS_ALPHABLENDENABLE, o->state == ST_DEPTH_TEST_BLEND);
                st = o->state;
            }
            float vc[8] = {o->pos[0], o->pos[1], o->pos[2], o->pos[3], (float)o->flip, 1 / vp_w, 1 / vp_h, 0};
            float pc[8] = {o->tint[0], o->tint[1], o->tint[2], o->tint[3], o->uvoff[0], o->uvoff[1], 0, 0};
            IDirect3DDevice9_SetVertexShaderConstantF(dev, 0, vc, 2);
            IDirect3DDevice9_SetPixelShaderConstantF(dev, 0, pc, 2);
            IDirect3DDevice9_SetTexture(dev, 0, (IDirect3DBaseTexture9 *)(o->src ? tex[o->src - 1] : sprite));
            HR(IDirect3DDevice9_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, 0, 2));
        }
    }
}

static IUnknown *warp12(char *out, size_t size)
{
    HMODULE m12 = load_dll("d3d12.dll"), mdx = load_dll("dxgi.dll");
    PFN_D3D12_CREATE_DEVICE create = (PFN_D3D12_CREATE_DEVICE)(void *)GetProcAddress(m12, "D3D12CreateDevice");
    typedef HRESULT (WINAPI *factory_t)(UINT, REFIID, void **);
    factory_t cf = (factory_t)(void *)GetProcAddress(mdx, "CreateDXGIFactory2");
    IDXGIFactory4 *f;
    IDXGIAdapter1 *a;
    ID3D12Device *d;
    HR(cf(0, &IID_IDXGIFactory4, (void **)&f));
    HR(IDXGIFactory4_EnumWarpAdapter(f, &IID_IDXGIAdapter1, (void **)&a));
    HR(create((IUnknown *)a, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&d));
    snprintf(out, size, "d3d12_on_warp");
    return (IUnknown *)d;
}

static int d3d9_init(const char *dll, struct result *r)
{
    IDirect3D9 *d3d;
    char extra[64] = "";
    /* 9on12: D3D9On12 が自分で D3D12 の装置を作る (アダプター 0 に合う)。
       9on12-warp: EnumWarpAdapter の D3D12 の装置を渡す (LUID がアダプター 0 と違うと使われない)。 */
    if (!strncmp(dll, "9on12", 5)) {
        HMODULE m = load_dll("d3d9.dll");
        create9on12_t c = (create9on12_t)(void *)GetProcAddress(m, "Direct3DCreate9On12");
        if (!c) fail("no Direct3DCreate9On12");
        args9on12 a = {0};
        a.Enable9On12 = TRUE;
        if (!strcmp(dll, "9on12-warp")) a.pD3D12Device = warp12(extra, sizeof(extra));
        else snprintf(extra, sizeof(extra), "d3d12_by_9on12");
        d3d = c(D3D_SDK_VERSION, &a, 1);
    } else {
        HMODULE m = load_dll(*dll ? dll : "d3d9.dll");
        create9_t c = (create9_t)(void *)GetProcAddress(m, "Direct3DCreate9");
        d3d = c(D3D_SDK_VERSION);
    }
    if (!d3d) fail("Direct3DCreate9 failed");
    D3DADAPTER_IDENTIFIER9 id;
    HR(IDirect3D9_GetAdapterIdentifier(d3d, 0, 0, &id));
    snprintf(r->driver, sizeof(r->driver), "%s|%s|%04lx:%04lx", id.Description, id.Driver, id.VendorId, id.DeviceId);
    for (char *c = r->driver; *c; c++) if (*c == ' ') *c = '_';

    HWND hwnd = hidden_window(64, 64);
    D3DPRESENT_PARAMETERS pp = {0};
    pp.BackBufferWidth = pp.BackBufferHeight = 64;
    pp.BackBufferFormat = D3DFMT_A8R8G8B8;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = hwnd;
    pp.Windowed = TRUE;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    HR(IDirect3D9_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &dev));
    char warp[160];
    warp_module_info(warp, sizeof(warp));
    snprintf(r->note, sizeof(r->note), "%s 9on12_dll=%d %s", extra, GetModuleHandleA("d3d9on12.dll") != NULL, warp);

    ID3DBlob *b = compile_hlsl(hlsl9, "vs", "vs_3_0");
    IDirect3DVertexShader9 *vs;
    IDirect3DPixelShader9 *ps;
    HR(IDirect3DDevice9_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(b), &vs));
    b = compile_hlsl(hlsl9, "ps", "ps_3_0");
    HR(IDirect3DDevice9_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(b), &ps));
    D3DVERTEXELEMENT9 el[] = {{0, 0, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0}, D3DDECL_END()};
    IDirect3DVertexDeclaration9 *decl;
    HR(IDirect3DDevice9_CreateVertexDeclaration(dev, el, &decl));
    IDirect3DVertexBuffer9 *vb;
    HR(IDirect3DDevice9_CreateVertexBuffer(dev, 32, D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT, &vb, NULL));
    float *v;
    HR(IDirect3DVertexBuffer9_Lock(vb, 0, 0, (void **)&v, 0));
    const float corners[8] = {0, 0, 1, 0, 0, 1, 1, 1};
    memcpy(v, corners, sizeof(corners));
    IDirect3DVertexBuffer9_Unlock(vb);

    HR(IDirect3DDevice9_CreateTexture(dev, TEX, TEX, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &sprite, NULL));
    D3DLOCKED_RECT lr;
    HR(IDirect3DTexture9_LockRect(sprite, 0, &lr, NULL, 0));
    for (int y = 0; y < TEX; y++)
        for (int x = 0; x < TEX; x++) {
            uint32_t p = sprite_pixels[y * TEX + x];
            ((uint32_t *)((uint8_t *)lr.pBits + y * lr.Pitch))[x] = (p & 0xff00ff00u) | (p & 0xff) << 16 | (p >> 16 & 0xff);
        }
    IDirect3DTexture9_UnlockRect(sprite, 0);
    int need_depth = 0;
    for (int i = 0; i < wl.ntargets; i++) {
        HR(IDirect3DDevice9_CreateTexture(dev, wl.targets[i].w, wl.targets[i].h, 1, D3DUSAGE_RENDERTARGET,
                                          D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tex[i], NULL));
        HR(IDirect3DTexture9_GetSurfaceLevel(tex[i], 0, &surf[i]));
        need_depth |= wl.targets[i].depth;
    }
    if (need_depth) HR(IDirect3DDevice9_CreateDepthStencilSurface(dev, W, H, D3DFMT_D16, D3DMULTISAMPLE_NONE, 0, FALSE, &depth, NULL));
    HR(IDirect3DDevice9_CreateQuery(dev, D3DQUERYTYPE_EVENT, &event));

    IDirect3DDevice9_SetVertexShader(dev, vs);
    IDirect3DDevice9_SetPixelShader(dev, ps);
    IDirect3DDevice9_SetVertexDeclaration(dev, decl);
    IDirect3DDevice9_SetStreamSource(dev, 0, vb, 0, 8);
    IDirect3DDevice9_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice9_SetRenderState(dev, D3DRS_LIGHTING, FALSE);
    IDirect3DDevice9_SetRenderState(dev, D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    IDirect3DDevice9_SetRenderState(dev, D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    IDirect3DDevice9_SetRenderState(dev, D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
    IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
    HR(IDirect3DDevice9_BeginScene(dev));
    for (int i = 0; i < wl.ninit; i++) {
        bind_target(wl.init[i].target);
        DWORD flags = D3DCLEAR_TARGET | (wl.init[i].clear_depth ? D3DCLEAR_ZBUFFER : 0);
        HR(IDirect3DDevice9_Clear(dev, 0, NULL, flags, color(wl.init[i].color), 1.0f, 0));
    }
    HR(IDirect3DDevice9_EndScene(dev));
    return 1;
}

static void d3d9_frame(void)
{
    HR(IDirect3DDevice9_BeginScene(dev));
    run(wl.ops, wl.nops);
    HR(IDirect3DDevice9_EndScene(dev));
}

static void d3d9_finish(void)
{
    HR(IDirect3DQuery9_Issue(event, D3DISSUE_END));
    while (IDirect3DQuery9_GetData(event, NULL, 0, D3DGETDATA_FLUSH) == S_FALSE) {}
}

static int d3d9_readback(uint8_t *rgba)
{
    const struct target_desc *t = &wl.targets[wl.readback];
    IDirect3DSurface9 *sys;
    HR(IDirect3DDevice9_CreateOffscreenPlainSurface(dev, t->w, t->h, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, NULL));
    HR(IDirect3DDevice9_GetRenderTargetData(dev, surf[wl.readback], sys));
    D3DLOCKED_RECT lr;
    HR(IDirect3DSurface9_LockRect(sys, &lr, NULL, D3DLOCK_READONLY));
    for (int y = 0; y < t->h; y++)
        for (int x = 0; x < t->w; x++) {
            const uint8_t *s = (const uint8_t *)lr.pBits + (size_t)y * lr.Pitch + x * 4;
            uint8_t *d = rgba + ((size_t)y * t->w + x) * 4;
            d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = s[3];
        }
    IDirect3DSurface9_UnlockRect(sys);
    return 1;
}

static void d3d9_shutdown(void) {}

const struct backend backend_d3d9 = {"d3d9", d3d9_init, d3d9_frame, d3d9_finish, d3d9_readback, d3d9_shutdown};
