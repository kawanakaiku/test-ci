/* SPDX-License-Identifier: MIT */
#define COBJMACROS
#ifdef _WIN32
#include <windows.h>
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
    unsigned vs_size, ps_size, constants_size, pixel, fog;
    DWORD vs[MAX_WORDS], ps[MAX_WORDS];
    float constants[MAX_CONST][4];
    float data[4];
};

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
    BOOL require_warp = !strcmp(backend, "warp");
    D3DADAPTER_IDENTIFIER9 identifier;
    HRESULT hr;

    if (!require_warp && strcmp(backend, "native"))
        return E_INVALIDARG;
    d3d = Direct3DCreate9(D3D_SDK_VERSION);
    if (!d3d)
        return E_FAIL;
    for (UINT adapter = 0; adapter < IDirect3D9_GetAdapterCount(d3d); ++adapter) {
        hr = IDirect3D9_GetAdapterIdentifier(d3d, adapter, 0, &identifier);
        if (FAILED(hr))
            continue;
        /* Microsoft Basic Render Driver is the system WARP adapter. */
        BOOL is_warp = identifier.VendorId == 0x1414 && identifier.DeviceId == 0x008c;
        if (require_warp && !is_warp)
            continue;
        pp.hDeviceWindow = CreateWindowExW(0, L"STATIC", L"sm3ref", WS_OVERLAPPEDWINDOW,
                                          0, 0, 64, 64, NULL, NULL, GetModuleHandleW(NULL), NULL);
        if (!pp.hDeviceWindow) {
            IDirect3D9_Release(d3d);
            return E_FAIL;
        }
        hr = IDirect3D9_CreateDevice(d3d, adapter, D3DDEVTYPE_HAL, pp.hDeviceWindow,
                                    flags, &pp, device);
        if (SUCCEEDED(hr)) {
            fprintf(stderr, "backend=%s vendor=%04lx device=%04lx\n",
                    is_warp ? "d3d9-warp" : "d3d9",
                    (unsigned long)identifier.VendorId, (unsigned long)identifier.DeviceId);
            IDirect3D9_Release(d3d);
            return hr;
        }
        DestroyWindow(pp.hDeviceWindow);
    }
    IDirect3D9_Release(d3d);
    if (require_warp)
        fprintf(stderr, "No available Microsoft Basic Render Driver\n");
    return E_FAIL;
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
    SETUP(IDirect3DDevice9_SetRenderState(d, D3DRS_FOGCOLOR, 0x00ffffff));
    SETUP(IDirect3DDevice9_CreateVertexDeclaration(d, layout, &draw->declaration));
    SETUP(IDirect3DDevice9_SetVertexDeclaration(d, draw->declaration));
#undef SETUP
    return D3D_OK;
}

static int read_sample(FILE *in, struct sample *s)
{
    int fields = fscanf(in, "%95s%u%u%u%u%u", s->id, &s->vs_size, &s->ps_size,
                        &s->pixel, &s->constants_size, &s->fog);
    if (fields == EOF)
        return 0;
    if (fields != 6 || !s->vs_size || s->vs_size > MAX_WORDS ||
        !s->ps_size || s->ps_size > MAX_WORDS || s->constants_size > MAX_CONST || s->pixel > 1 || s->fog > 1)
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
    DRAW("fog", IDirect3DDevice9_SetRenderState(d, D3DRS_FOGENABLE, s->fog));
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
    printf("result %s ok %08" PRIx32 " %08" PRIx32 " %08" PRIx32 " %08" PRIx32 "\n",
           s->id, pixel[0], pixel[1], pixel[2], pixel[3]);
done:
    if (FAILED(hr))
        printf("result %s %s %08" PRIx32 "\n", s->id, step, (uint32_t)hr);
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
