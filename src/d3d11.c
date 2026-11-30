/* D3D11 の裏方 (WARP)。命令の列を毎枚そのまま直の文脈で流す。
 * 一部の Clear: 色は ID3D11DeviceContext1::ClearView、深度は四角を ALWAYS で描いて 1.0 を書く
 * (D3D11 の ClearDepthStencilView には矩形が無い)。 */
#define COBJMACROS
#define CINTERFACE
#include "bench.h"
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <string.h>

const char hlsl_quad[] =
    "cbuffer D : register(b0) { float4 rect; float4 tint; float2 uvoff; float flip; float pad; };\n"
    "Texture2D tex : register(t0); SamplerState smp : register(s0);\n"
    "struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
    "V vs(uint id : SV_VertexID) { float2 c = float2(id & 1, id >> 1); V o;\n"
    "  o.uv = float2(c.x, flip > 0.5 ? 1 - c.y : c.y); float2 p = rect.xy + c * rect.zw;\n"
    "  o.pos = float4(p, 0.5, 1); return o; }\n"
    "float4 ps(V i) : SV_Target { return tex.Sample(smp, i.uv + uvoff) * tint; }\n"
    "V vs_clear(uint id : SV_VertexID) { float2 c = float2(id & 1, id >> 1); V o; o.uv = c;\n"
    "  o.pos = float4(rect.xy + c * rect.zw, 1, 1); return o; }\n"
    "float4 ps_clear(V i) : SV_Target { return tint; }\n";

static pD3DCompile compile_fn;

ID3DBlob *compile_hlsl(const char *src, const char *entry, const char *profile)
{
    if (!compile_fn) {
        HMODULE m = load_dll("d3dcompiler_47.dll");
        compile_fn = (pD3DCompile)(void *)GetProcAddress(m, "D3DCompile");
        if (!compile_fn) fail("no D3DCompile");
    }
    ID3DBlob *code = NULL, *err = NULL;
    HRESULT hr = compile_fn(src, strlen(src), "swbench", NULL, NULL, entry, profile, 0, 0, &code, &err);
    if (FAILED(hr)) fail("D3DCompile %s %s %#lx %s", entry, profile, hr,
                         err ? (const char *)ID3D10Blob_GetBufferPointer(err) : "");
    return code;
}

/* 読み込まれた d3d10warp.dll の場所と版。 */
void warp_module_info(char *out, size_t size)
{
    HMODULE m = GetModuleHandleA("d3d10warp.dll");
    char path[MAX_PATH] = "-";
    if (m) GetModuleFileNameA(m, path, sizeof(path));
    char ver[64] = "-";
    DWORD handle, len = m ? GetFileVersionInfoSizeA(path, &handle) : 0;
    if (len) {
        void *buf = malloc(len);
        VS_FIXEDFILEINFO *fi;
        UINT n;
        if (buf && GetFileVersionInfoA(path, 0, len, buf) && VerQueryValueA(buf, "\\", (void **)&fi, &n))
            snprintf(ver, sizeof(ver), "%u.%u.%u.%u", HIWORD(fi->dwFileVersionMS), LOWORD(fi->dwFileVersionMS),
                     HIWORD(fi->dwFileVersionLS), LOWORD(fi->dwFileVersionLS));
        free(buf);
    }
    for (char *c = path; *c; c++) if (*c == ' ') *c = '_';
    snprintf(out, size, "warp_dll=%s warp_ver=%s", path, ver);
}

void adapter_info(IDXGIAdapter1 *a, char *out, size_t size)
{
    DXGI_ADAPTER_DESC1 d;
    IDXGIAdapter1_GetDesc1(a, &d);
    char name[128];
    WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, name, sizeof(name), NULL, NULL);
    for (char *c = name; *c; c++) if (*c == ' ') *c = '_';
    snprintf(out, size, "%s|%04x:%04x|flags=%u", name, d.VendorId, d.DeviceId, d.Flags);
}

static ID3D11Device *dev;
static ID3D11DeviceContext *ctx;
static ID3D11DeviceContext1 *ctx1;
static ID3D11Texture2D *tex[MAX_TARGETS], *depth_tex, *sprite;
static ID3D11RenderTargetView *rtv[MAX_TARGETS];
static ID3D11DepthStencilView *dsv;
static ID3D11ShaderResourceView *srv[1 + MAX_TARGETS];
static ID3D11VertexShader *vs, *vs_clear;
static ID3D11PixelShader *ps, *ps_clear;
static ID3D11Buffer *cb;
static ID3D11BlendState *blend_alpha, *blend_nowrite;
static ID3D11DepthStencilState *ds_state[ST_COUNT], *ds_clear;
static ID3D11RasterizerState *raster;
static ID3D11Query *event;
static int cur_target;
static D3D11_VIEWPORT cur_vp;

#define HR(call) do { HRESULT hr_ = (call); if (FAILED(hr_)) fail("%s = %#lx", #call, hr_); } while (0)

static void set_constants(const float *v)
{
    D3D11_MAPPED_SUBRESOURCE m;
    HR(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m));
    memcpy(m.pData, v, 48);
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)cb, 0);
}

static void bind_target(int t)
{
    cur_target = t;
    ID3D11ShaderResourceView *none = NULL;
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &none);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv[t], wl.targets[t].depth ? dsv : NULL);
}

static void clear(const struct op *o)
{
    int t = cur_target;
    if (!o->rect[2]) {
        if (o->clear_color) ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv[t], o->color);
        if (o->clear_depth) ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, 1, 0);
        return;
    }
    if (o->clear_color) {
        D3D11_RECT r = {o->rect[0], o->rect[1], o->rect[0] + o->rect[2], o->rect[1] + o->rect[3]};
        ID3D11DeviceContext1_ClearView(ctx1, (ID3D11View *)rtv[t], o->color, &r, 1);
    }
    if (o->clear_depth) {
        D3D11_VIEWPORT full = {0, 0, (float)wl.targets[t].w, (float)wl.targets[t].h, 0, 1};
        float tw = (float)wl.targets[t].w, th = (float)wl.targets[t].h;
        float c[12] = {o->rect[0] / tw * 2 - 1, 1 - (o->rect[1] + o->rect[3]) / th * 2,
                       o->rect[2] / tw * 2, o->rect[3] / th * 2, 0, 0, 0, 0, 0, 0, 0, 0};
        set_constants(c);
        ID3D11DeviceContext_RSSetViewports(ctx, 1, &full);
        ID3D11DeviceContext_VSSetShader(ctx, vs_clear, NULL, 0);
        ID3D11DeviceContext_PSSetShader(ctx, ps_clear, NULL, 0);
        ID3D11DeviceContext_OMSetBlendState(ctx, blend_nowrite, NULL, 0xffffffff);
        ID3D11DeviceContext_OMSetDepthStencilState(ctx, ds_clear, 0);
        ID3D11DeviceContext_Draw(ctx, 4, 0);
        ID3D11DeviceContext_RSSetViewports(ctx, 1, &cur_vp);
        ID3D11DeviceContext_VSSetShader(ctx, vs, NULL, 0);
        ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
    }
}

static void run(const struct op *ops, int n)
{
    for (int i = 0; i < n; i++) {
        const struct op *o = &ops[i];
        if (o->kind == OP_BEGIN) {
            bind_target(o->target);
        } else if (o->kind == OP_VIEWPORT) {
            cur_vp = (D3D11_VIEWPORT){(float)o->rect[0], (float)o->rect[1], (float)o->rect[2], (float)o->rect[3], 0, 1};
            ID3D11DeviceContext_RSSetViewports(ctx, 1, &cur_vp);
        } else if (o->kind == OP_CLEAR) {
            clear(o);
        } else if (o->kind == OP_DRAW) {
            float c[12] = {o->pos[0], o->pos[1], o->pos[2], o->pos[3], o->tint[0], o->tint[1], o->tint[2],
                           o->tint[3], o->uvoff[0], o->uvoff[1], (float)o->flip, 0};
            set_constants(c);
            ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &srv[o->src]);
            ID3D11DeviceContext_OMSetBlendState(ctx, o->state == ST_DEPTH_TEST_BLEND ? blend_alpha : NULL, NULL, 0xffffffff);
            ID3D11DeviceContext_OMSetDepthStencilState(ctx, ds_state[o->state], 0);
            ID3D11DeviceContext_Draw(ctx, 4, 0);
        }
    }
}

static ID3D11Texture2D *make_texture(int w, int h, DXGI_FORMAT f, UINT bind, const void *data)
{
    D3D11_TEXTURE2D_DESC d = {0};
    d.Width = w;
    d.Height = h;
    d.MipLevels = d.ArraySize = 1;
    d.Format = f;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = bind;
    D3D11_SUBRESOURCE_DATA init = {data, (UINT)w * 4, 0};
    ID3D11Texture2D *t;
    HR(ID3D11Device_CreateTexture2D(dev, &d, data ? &init : NULL, &t));
    return t;
}

static int d3d11_init(const char *dll, struct result *r)
{
    D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0}, got;
    D3D_DRIVER_TYPE type = !strcmp(dll, "hw") ? D3D_DRIVER_TYPE_HARDWARE : D3D_DRIVER_TYPE_WARP;
    HR(D3D11CreateDevice(NULL, type, NULL, 0, levels, 2, D3D11_SDK_VERSION, &dev, &got, &ctx));
    HR(ID3D11DeviceContext_QueryInterface(ctx, &IID_ID3D11DeviceContext1, (void **)&ctx1));
    IDXGIDevice *xd;
    IDXGIAdapter *a;
    IDXGIAdapter1 *a1;
    HR(ID3D11Device_QueryInterface(dev, &IID_IDXGIDevice, (void **)&xd));
    HR(IDXGIDevice_GetAdapter(xd, &a));
    HR(IDXGIAdapter_QueryInterface(a, &IID_IDXGIAdapter1, (void **)&a1));
    adapter_info(a1, r->driver, sizeof(r->driver));
    char warp[160];
    warp_module_info(warp, sizeof(warp));
    snprintf(r->note, sizeof(r->note), "fl=%#x %s", got, warp);

    ID3DBlob *b;
    b = compile_hlsl(hlsl_quad, "vs", "vs_4_0");
    HR(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &vs));
    b = compile_hlsl(hlsl_quad, "vs_clear", "vs_4_0");
    HR(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &vs_clear));
    b = compile_hlsl(hlsl_quad, "ps", "ps_4_0");
    HR(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps));
    b = compile_hlsl(hlsl_quad, "ps_clear", "ps_4_0");
    HR(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps_clear));

    D3D11_BUFFER_DESC bd = {48, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
    HR(ID3D11Device_CreateBuffer(dev, &bd, NULL, &cb));
    D3D11_BLEND_DESC bl = {0};
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_SRC_ALPHA;
    bl.RenderTarget[0].DestBlend = bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOp = bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].RenderTargetWriteMask = 0xf;
    HR(ID3D11Device_CreateBlendState(dev, &bl, &blend_alpha));
    bl.RenderTarget[0].BlendEnable = FALSE;
    bl.RenderTarget[0].RenderTargetWriteMask = 0;
    HR(ID3D11Device_CreateBlendState(dev, &bl, &blend_nowrite));
    for (int s = 0; s <= ST_COUNT; s++) {
        D3D11_DEPTH_STENCIL_DESC dd = {0};
        dd.DepthEnable = s != ST_NODEPTH;
        dd.DepthWriteMask = s == ST_DEPTH_WRITE || s == ST_COUNT ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
        dd.DepthFunc = s == ST_COUNT ? D3D11_COMPARISON_ALWAYS : D3D11_COMPARISON_LESS_EQUAL;
        HR(ID3D11Device_CreateDepthStencilState(dev, &dd, s == ST_COUNT ? &ds_clear : &ds_state[s]));
    }
    D3D11_RASTERIZER_DESC rd = {0};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    HR(ID3D11Device_CreateRasterizerState(dev, &rd, &raster));
    D3D11_SAMPLER_DESC sd = {0};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    ID3D11SamplerState *smp;
    HR(ID3D11Device_CreateSamplerState(dev, &sd, &smp));

    sprite = make_texture(TEX, TEX, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, sprite_pixels);
    HR(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)sprite, NULL, &srv[0]));
    int need_depth = 0;
    for (int i = 0; i < wl.ntargets; i++) {
        tex[i] = make_texture(wl.targets[i].w, wl.targets[i].h, DXGI_FORMAT_R8G8B8A8_UNORM,
                              D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, NULL);
        HR(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)tex[i], NULL, &rtv[i]));
        HR(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)tex[i], NULL, &srv[1 + i]));
        need_depth |= wl.targets[i].depth;
    }
    if (need_depth) {
        D3D11_TEXTURE2D_DESC d = {0};
        d.Width = W;
        d.Height = H;
        d.MipLevels = d.ArraySize = 1;
        d.Format = DXGI_FORMAT_D16_UNORM;
        d.SampleDesc.Count = 1;
        d.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        HR(ID3D11Device_CreateTexture2D(dev, &d, NULL, &depth_tex));
        HR(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)depth_tex, NULL, &dsv));
    }
    D3D11_QUERY_DESC qd = {D3D11_QUERY_EVENT, 0};
    HR(ID3D11Device_CreateQuery(dev, &qd, &event));

    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_VSSetShader(ctx, vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &cb);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &cb);
    ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, &smp);
    ID3D11DeviceContext_RSSetState(ctx, raster);
    for (int i = 0; i < wl.ninit; i++) {
        bind_target(wl.init[i].target);
        struct op o = wl.init[i];
        memset(o.rect, 0, sizeof(o.rect));
        clear(&o);
    }
    return 1;
}

static void d3d11_frame(void)
{
    run(wl.ops, wl.nops);
}

static void d3d11_finish(void)
{
    ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)event);
    while (ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)event, NULL, 0, 0) == S_FALSE) {}
}

static int d3d11_readback(uint8_t *rgba)
{
    const struct target_desc *t = &wl.targets[wl.readback];
    D3D11_TEXTURE2D_DESC d = {0};
    d.Width = t->w;
    d.Height = t->h;
    d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_STAGING;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D *staging;
    HR(ID3D11Device_CreateTexture2D(dev, &d, NULL, &staging));
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)staging, (ID3D11Resource *)tex[wl.readback]);
    D3D11_MAPPED_SUBRESOURCE m;
    HR(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &m));
    for (int y = 0; y < t->h; y++) memcpy(rgba + (size_t)y * t->w * 4, (uint8_t *)m.pData + (size_t)y * m.RowPitch, t->w * 4);
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging, 0);
    return 1;
}

static void d3d11_shutdown(void) {}

const struct backend backend_d3d11 = {"d3d11", d3d11_init, d3d11_frame, d3d11_finish, d3d11_readback, d3d11_shutdown};
