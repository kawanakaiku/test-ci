/* SPDX-License-Identifier: MIT */
#define COBJMACROS
#ifdef _WIN32
#define INITGUID
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <d3d9on12.h>
#endif
#include <d3d9.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#ifndef _WIN32
int d9_open(const char *so, int fd);
HRESULT d9_create(DWORD flags, D3DPRESENT_PARAMETERS *pp, void **dev);
#endif

enum { RT_SIZE = 16, MAX_WORDS = 1024, MAX_CONST = 256 };

struct draw {
    IDirect3DDevice9 *device;
    IDirect3DSurface9 *target, *staging;
    IDirect3DVertexDeclaration9 *declaration;
};

struct vertex {
    float position[4], data[4];
};

struct sample {
    char id[96];
    unsigned vs_size, ps_size, constants_size, pixel;
    DWORD vs[MAX_WORDS], ps[MAX_WORDS];
    float constants[MAX_CONST][4];
    float data[4];
};

#ifdef _WIN32
typedef IDirect3D9 *(WINAPI *create9on12_fn)(UINT, D3D9ON12_ARGS *, UINT);

static IDirect3D9 *open_warp(ID3D12Device **warp_device)
{
    HMODULE module = GetModuleHandleW(L"d3d9.dll");
    IDXGIFactory4 *factory = NULL;
    IDXGIAdapter1 *adapter = NULL;
    ID3D12Device *device = NULL;
    IDirect3D9 *d3d = NULL;
    D3D9ON12_ARGS args = {0};
    create9on12_fn create;
    HRESULT hr;

    create = (create9on12_fn)GetProcAddress(module, "Direct3DCreate9On12");
    if (!create) {
        fprintf(stderr, "Direct3DCreate9On12 export unavailable\n");
        return NULL;
    }
    hr = CreateDXGIFactory1(&IID_IDXGIFactory4, (void **)&factory);
    if (SUCCEEDED(hr))
        hr = IDXGIFactory4_EnumWarpAdapter(factory, &IID_IDXGIAdapter1, (void **)&adapter);
    if (SUCCEEDED(hr))
        hr = D3D12CreateDevice((IUnknown *)adapter, D3D_FEATURE_LEVEL_11_0,
                              &IID_ID3D12Device, (void **)&device);
    if (SUCCEEDED(hr)) {
        args.Enable9On12 = TRUE;
        args.pD3D12Device = (IUnknown *)device;
        args.NodeMask = 1;
        d3d = create(D3D_SDK_VERSION, &args, 1);
        if (d3d) {
            *warp_device = device;
            device = NULL;
        }
    } else {
        fprintf(stderr, "D3D12 WARP %08lx\n", (unsigned long)hr);
    }
    if (device) ID3D12Device_Release(device);
    if (adapter) IDXGIAdapter1_Release(adapter);
    if (factory) IDXGIFactory4_Release(factory);
    return d3d;
}
#endif

static HRESULT open_device(const char *backend, IDirect3DDevice9 **device)
{
    D3DPRESENT_PARAMETERS pp = {0};
    DWORD flags = D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE;

    pp.Windowed = TRUE;
    pp.BackBufferWidth = RT_SIZE;
    pp.BackBufferHeight = RT_SIZE;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
#ifdef _WIN32
    IDirect3D9 *d3d;
    ID3D12Device *warp_device = NULL;
    D3DADAPTER_IDENTIFIER9 identifier;
    HRESULT hr;

    if (!strcmp(backend, "warp")) {
        d3d = open_warp(&warp_device);
    } else if (!strcmp(backend, "native")) {
        d3d = Direct3DCreate9(D3D_SDK_VERSION);
    } else {
        return E_INVALIDARG;
    }
    if (!d3d)
        return E_FAIL;
    if (SUCCEEDED(IDirect3D9_GetAdapterIdentifier(d3d, 0, 0, &identifier)))
        fprintf(stderr, "adapter=%s vendor=%04lx device=%04lx\n", identifier.Description,
                (unsigned long)identifier.VendorId, (unsigned long)identifier.DeviceId);
    pp.hDeviceWindow = CreateWindowExW(0, L"STATIC", L"sm3ref", WS_OVERLAPPEDWINDOW,
                                      0, 0, 64, 64, NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (!pp.hDeviceWindow) {
        IDirect3D9_Release(d3d);
        if (warp_device) ID3D12Device_Release(warp_device);
        return E_FAIL;
    }
    hr = IDirect3D9_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, pp.hDeviceWindow, flags, &pp, device);
    IDirect3D9_Release(d3d);
    if (SUCCEEDED(hr) && !strcmp(backend, "warp")) {
        IDirect3DDevice9On12 *interop;
        ID3D12Device *underlying = NULL;
        hr = IDirect3DDevice9_QueryInterface(*device, &IID_IDirect3DDevice9On12, (void **)&interop);
        if (SUCCEEDED(hr)) {
            hr = IDirect3DDevice9On12_GetD3D12Device(interop, &IID_ID3D12Device, (void **)&underlying);
            if (SUCCEEDED(hr)) {
                IUnknown *requested = NULL, *actual = NULL;
                hr = ID3D12Device_QueryInterface(warp_device, &IID_IUnknown, (void **)&requested);
                if (SUCCEEDED(hr))
                    hr = ID3D12Device_QueryInterface(underlying, &IID_IUnknown, (void **)&actual);
                if (SUCCEEDED(hr) && requested != actual)
                    hr = E_FAIL;
                if (actual) IUnknown_Release(actual);
                if (requested) IUnknown_Release(requested);
                ID3D12Device_Release(underlying);
            }
            IDirect3DDevice9On12_Release(interop);
        }
        if (SUCCEEDED(hr))
            fprintf(stderr, "backend=9on12-warp\n");
    } else if (SUCCEEDED(hr)) {
        IDirect3DDevice9On12 *interop;
        if (SUCCEEDED(IDirect3DDevice9_QueryInterface(*device, &IID_IDirect3DDevice9On12, (void **)&interop))) {
            fprintf(stderr, "backend=9on12-auto\n");
            IDirect3DDevice9On12_Release(interop);
        } else {
            fprintf(stderr, "backend=d3d9\n");
        }
    }
    if (warp_device) ID3D12Device_Release(warp_device);
    return hr;
#else
    if (!d9_open(backend, -1))
        return E_FAIL;
    return d9_create(flags, &pp, (void **)device);
#endif
}

static HRESULT prepare(const char *backend, struct draw *draw)
{
    static const D3DVERTEXELEMENT9 layout[] = {
        {0,  0, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0},
        {0, 16, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0},
        D3DDECL_END()
    };
    D3DCAPS9 caps;
    HRESULT hr = open_device(backend, &draw->device);
    IDirect3DDevice9 *d = draw->device;

#define SETUP(call) do { \
        hr = (call); \
        if (FAILED(hr)) { \
            fprintf(stderr, "%s %08lx\n", #call, (unsigned long)hr); \
            return hr; \
        } \
    } while (0)
    if (FAILED(hr))
        return hr;
    SETUP(IDirect3DDevice9_GetDeviceCaps(d, &caps));
    fprintf(stderr, "vs=%04x ps=%04x const=%u\n",
            (unsigned)caps.VertexShaderVersion & 0xffff, (unsigned)caps.PixelShaderVersion & 0xffff,
            (unsigned)caps.MaxVertexShaderConst);
    SETUP(IDirect3DDevice9_CreateRenderTarget(d, RT_SIZE, RT_SIZE, D3DFMT_A32B32G32R32F,
          D3DMULTISAMPLE_NONE, 0, FALSE, &draw->target, NULL));
    SETUP(IDirect3DDevice9_CreateOffscreenPlainSurface(d, RT_SIZE, RT_SIZE, D3DFMT_A32B32G32R32F,
          D3DPOOL_SYSTEMMEM, &draw->staging, NULL));
    SETUP(IDirect3DDevice9_SetRenderTarget(d, 0, draw->target));
    SETUP(IDirect3DDevice9_SetRenderState(d, D3DRS_ZENABLE, FALSE));
    SETUP(IDirect3DDevice9_SetRenderState(d, D3DRS_CULLMODE, D3DCULL_NONE));
    SETUP(IDirect3DDevice9_CreateVertexDeclaration(d, layout, &draw->declaration));
    SETUP(IDirect3DDevice9_SetVertexDeclaration(d, draw->declaration));
#undef SETUP
    return D3D_OK;
}

static int read_sample(FILE *in, struct sample *s)
{
    int fields = fscanf(in, "%95s%u%u%u%u", s->id, &s->vs_size, &s->ps_size,
                        &s->pixel, &s->constants_size);
    if (fields == EOF)
        return 0;
    if (fields != 5 || !s->vs_size || s->vs_size > MAX_WORDS ||
        !s->ps_size || s->ps_size > MAX_WORDS || s->constants_size > MAX_CONST || s->pixel > 1)
        return -1;
    for (unsigned i = 0; i < s->vs_size + s->ps_size; ++i) {
        uint32_t word;
        if (fscanf(in, "%" SCNx32, &word) != 1)
            return -1;
        if (i < s->vs_size)
            s->vs[i] = word;
        else
            s->ps[i - s->vs_size] = word;
    }
    for (unsigned i = 0; i < 4 + 4 * s->constants_size; ++i) {
        uint32_t word;
        if (fscanf(in, "%" SCNx32, &word) != 1)
            return -1;
        if (i < 4)
            memcpy(&s->data[i], &word, sizeof(word));
        else
            memcpy(&s->constants[(i - 4) / 4][i % 4], &word, sizeof(word));
    }
    return s->vs[s->vs_size - 1] == 0xffff && s->ps[s->ps_size - 1] == 0xffff ? 1 : -1;
}

static void render(struct draw *draw, const struct sample *s)
{
    struct vertex triangle[3] = {
        {{-1.f,  1.f, .5f, 1.f}, {0}},
        {{ 3.f,  1.f, .5f, 1.f}, {0}},
        {{-1.f, -3.f, .5f, 1.f}, {0}},
    };
    IDirect3DDevice9 *d = draw->device;
    IDirect3DVertexShader9 *vs = NULL;
    IDirect3DPixelShader9 *ps = NULL;
    D3DLOCKED_RECT map;
    const char *step;
    uint32_t pixel[4], guard[4];
    HRESULT hr, end;

#define DRAW(label, call) do { step = (label); if (FAILED(hr = (call))) goto done; } while (0)
    for (unsigned i = 0; i < 3; ++i)
        memcpy(triangle[i].data, s->data, sizeof(s->data));
    DRAW("create-vs", IDirect3DDevice9_CreateVertexShader(d, s->vs, &vs));
    DRAW("create-ps", IDirect3DDevice9_CreatePixelShader(d, s->ps, &ps));
    DRAW("set-vs", IDirect3DDevice9_SetVertexShader(d, vs));
    DRAW("set-ps", IDirect3DDevice9_SetPixelShader(d, ps));
    if (s->constants_size) {
        if (s->pixel)
            DRAW("const-ps", IDirect3DDevice9_SetPixelShaderConstantF(d, 0, s->constants[0], s->constants_size));
        else
            DRAW("const-vs", IDirect3DDevice9_SetVertexShaderConstantF(d, 0, s->constants[0], s->constants_size));
    }
    DRAW("clear", IDirect3DDevice9_Clear(d, 0, NULL, D3DCLEAR_TARGET, 0x192b5b81, 1.f, 0));
    DRAW("begin", IDirect3DDevice9_BeginScene(d));
    hr = IDirect3DDevice9_DrawPrimitiveUP(d, D3DPT_TRIANGLELIST, 1, triangle, sizeof(*triangle));
    end = IDirect3DDevice9_EndScene(d);
    step = "draw";
    if (FAILED(hr))
        goto done;
    DRAW("end", end);
    DRAW("copy", IDirect3DDevice9_GetRenderTargetData(d, draw->target, draw->staging));
    DRAW("lock", IDirect3DSurface9_LockRect(draw->staging, &map, NULL, D3DLOCK_READONLY));
    memcpy(pixel, (const char *)map.pBits + (RT_SIZE / 2) * map.Pitch + (RT_SIZE / 2) * sizeof(pixel), sizeof(pixel));
    memcpy(guard, (const char *)map.pBits + (RT_SIZE / 2 + 1) * map.Pitch + (RT_SIZE / 2) * sizeof(guard), sizeof(guard));
    DRAW("unlock", IDirect3DSurface9_UnlockRect(draw->staging));
    if (memcmp(pixel, guard, sizeof(pixel))) {
        step = "nonuniform";
        hr = E_FAIL;
        goto done;
    }
    printf("%s ok %08" PRIx32 " %08" PRIx32 " %08" PRIx32 " %08" PRIx32 "\n",
           s->id, pixel[0], pixel[1], pixel[2], pixel[3]);
done:
    if (FAILED(hr))
        printf("%s %s %08" PRIx32 "\n", s->id, step, (uint32_t)hr);
    if (ps) IDirect3DPixelShader9_Release(ps);
    if (vs) IDirect3DVertexShader9_Release(vs);
    fflush(stdout);
#undef DRAW
}

int main(int argc, char **argv)
{
    struct sample sample;
    struct draw draw = {0};
    FILE *in;
    HRESULT hr;
    int status = 0;

    if (argc != 3) {
        fprintf(stderr, "probe <d3dadapter9.so | native | warp> <cases.txt>\n");
        return 2;
    }
    in = fopen(argv[2], "r");
    if (!in) {
        perror("cases");
        return 2;
    }
    hr = prepare(argv[1], &draw);
    if (SUCCEEDED(hr))
        while ((status = read_sample(in, &sample)) > 0)
            render(&draw, &sample);
    else
        fprintf(stderr, "prepare %08lx\n", (unsigned long)hr);
    if (draw.declaration) IDirect3DVertexDeclaration9_Release(draw.declaration);
    if (draw.staging) IDirect3DSurface9_Release(draw.staging);
    if (draw.target) IDirect3DSurface9_Release(draw.target);
    if (draw.device) IDirect3DDevice9_Release(draw.device);
    fclose(in);
    if (status < 0)
        fprintf(stderr, "invalid sample\n");
    return status < 0 || FAILED(hr);
}
