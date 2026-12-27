/* SPDX-License-Identifier: MIT */
#define COBJMACROS
#ifdef _WIN32
#include <windows.h>
#endif
#include <d3d9.h>
#include <stdio.h>
#include <stdlib.h>

#ifndef _WIN32
int d9_open(const char *so, int fd);
HRESULT d9_create(DWORD flags, D3DPRESENT_PARAMETERS *params, void **device);
#endif

enum { WIDTH = 80, HEIGHT = 45 };

struct vertex
{
    float x, y, z, rhw;
    DWORD diffuse;
};

static void check(HRESULT hr, const char *operation)
{
    if (FAILED(hr))
    {
        fprintf(stderr, "%s: %#lx\n", operation, (unsigned long)(unsigned int)hr);
        exit(2);
    }
}
#define CHECK(operation) check((operation), #operation)

static IDirect3DDevice9 *open_device(const char *backend)
{
    const DWORD flags = D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE;
    IDirect3DDevice9 *device = NULL;
    D3DPRESENT_PARAMETERS params = {0};

    params.Windowed = TRUE;
    params.BackBufferWidth = WIDTH;
    params.BackBufferHeight = HEIGHT;
    params.BackBufferFormat = D3DFMT_X8R8G8B8;
    params.BackBufferCount = 1;
    params.SwapEffect = D3DSWAPEFFECT_DISCARD;
#ifdef _WIN32
    IDirect3D9 *d3d = Direct3DCreate9(D3D_SDK_VERSION);
    UINT adapter;

    (void)backend;
    if (!d3d) CHECK(E_FAIL);
    for (adapter = 0; adapter < IDirect3D9_GetAdapterCount(d3d); ++adapter)
    {
        D3DADAPTER_IDENTIFIER9 id;
        CHECK(IDirect3D9_GetAdapterIdentifier(d3d, adapter, 0, &id));
        /* Microsoft Basic Render Driver */
        if (id.VendorId != 0x1414 || id.DeviceId != 0x008c) continue;
        params.hDeviceWindow = CreateWindowExW(0, L"STATIC", L"dsvsmall", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                0, 0, WIDTH, HEIGHT, NULL, NULL, GetModuleHandleW(NULL), NULL);
        if (!params.hDeviceWindow) CHECK(E_FAIL);
        CHECK(IDirect3D9_CreateDevice(d3d, adapter, D3DDEVTYPE_HAL,
                params.hDeviceWindow, flags, &params, &device));
        break;
    }
    IDirect3D9_Release(d3d);
    if (!device) check(E_FAIL, "Microsoft Basic Render Driver");
#else
    if (!d9_open(backend, -1)) check(E_FAIL, "d9_open");
    CHECK(d9_create(flags, &params, (void **)&device));
#endif
    return device;
}

static void draw(IDirect3DDevice9 *device, float z, DWORD color)
{
    const struct vertex vertices[] = {
        {-0.5f, -0.5f, z, 1, color},
        {2 * WIDTH - 0.5f, -0.5f, z, 1, color},
        {-0.5f, 2 * HEIGHT - 0.5f, z, 1, color},
    };

    CHECK(IDirect3DDevice9_DrawPrimitiveUP(device, D3DPT_TRIANGLELIST, 1, vertices, sizeof(*vertices)));
}

static IDirect3DSurface9 *make_target(IDirect3DDevice9 *device, UINT width, UINT height)
{
    IDirect3DSurface9 *target;
    CHECK(IDirect3DDevice9_CreateRenderTarget(device, width, height, D3DFMT_X8R8G8B8,
            D3DMULTISAMPLE_NONE, 0, FALSE, &target, NULL));
    return target;
}

static void count_pixels(IDirect3DDevice9 *device, IDirect3DSurface9 *color, IDirect3DSurface9 *readback,
        unsigned int counts[4])
{
    D3DLOCKED_RECT map;
    unsigned int x, y;

    CHECK(IDirect3DDevice9_GetRenderTargetData(device, color, readback));
    CHECK(IDirect3DSurface9_LockRect(readback, &map, NULL, D3DLOCK_READONLY));
    for (y = 0; y < HEIGHT; ++y)
    {
        const DWORD *row = (const DWORD *)((const char *)map.pBits + y * map.Pitch);
        for (x = 0; x < WIDTH; ++x)
        {
            switch (row[x] & 0xffffff)
            {
                case 0xff0000: ++counts[0]; break;
                case 0x00ff00: ++counts[1]; break;
                case 0x000000: ++counts[2]; break;
                default: ++counts[3]; break;
            }
        }
    }
    CHECK(IDirect3DSurface9_UnlockRect(readback));
}

static void measure(IDirect3DDevice9 *device, const char *name, UINT depth_width, UINT depth_height)
{
    IDirect3DSurface9 *color = make_target(device, WIDTH, HEIGHT);
    IDirect3DSurface9 *depth_target = make_target(device, depth_width, depth_height);
    IDirect3DSurface9 *depth, *readback;
    unsigned int enabled;
    DWORD flags;

    CHECK(IDirect3DDevice9_CreateDepthStencilSurface(device, depth_width, depth_height,
            D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, FALSE, &depth, NULL));
    CHECK(IDirect3DDevice9_CreateOffscreenPlainSurface(device, WIDTH, HEIGHT,
            D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &readback, NULL));

    for (enabled = 1; ; --enabled)
    {
        IDirect3DSurface9 *bound_depth, *bound_color;
        unsigned int counts[4] = {0};
        const DWORD clear_color = 0xff000000;

        /* 深度の初期値は寸法の合うカラー面を使って設定する。 */
        CHECK(IDirect3DDevice9_SetRenderTarget(device, 0, depth_target));
        CHECK(IDirect3DDevice9_SetDepthStencilSurface(device, depth));
        CHECK(IDirect3DDevice9_Clear(device, 0, NULL, D3DCLEAR_ZBUFFER, 0, 1, 0));
        CHECK(IDirect3DDevice9_ColorFill(device, color, NULL, clear_color));
        CHECK(IDirect3DDevice9_SetRenderTarget(device, 0, color));
        CHECK(IDirect3DDevice9_SetDepthStencilSurface(device, depth));
        CHECK(IDirect3DDevice9_GetRenderTarget(device, 0, &bound_color));
        CHECK(IDirect3DDevice9_GetDepthStencilSurface(device, &bound_depth));

        CHECK(IDirect3DDevice9_SetRenderState(device, D3DRS_ZENABLE, enabled));
        CHECK(IDirect3DDevice9_BeginScene(device));
        draw(device, 0.25f, 0xffff0000);
        draw(device, 0.75f, 0xff00ff00);
        CHECK(IDirect3DDevice9_EndScene(device));

        count_pixels(device, color, readback, counts);
        printf("9 %s depth=%u rtv=%s dsv=%s red=%u green=%u black=%u other=%u\n",
                name, enabled, bound_color == color ? "new" : "other", bound_depth == depth ? "new" : "other",
                counts[0], counts[1], counts[2], counts[3]);
        IDirect3DSurface9_Release(bound_depth);
        IDirect3DSurface9_Release(bound_color);
        if (!enabled) break;
    }
    for (flags = D3DCLEAR_TARGET; flags <= (D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER); flags += D3DCLEAR_ZBUFFER)
    {
        unsigned int counts[4] = {0};
        HRESULT hr;

        CHECK(IDirect3DDevice9_ColorFill(device, color, NULL, 0xff000000));
        hr = IDirect3DDevice9_Clear(device, 0, NULL, flags, 0xffff0000, 0, 0);
        count_pixels(device, color, readback, counts);
        printf("9 %s clear=%lu hr=%#lx red=%u green=%u black=%u other=%u\n",
                name, (unsigned long)flags, (unsigned long)(unsigned int)hr,
                counts[0], counts[1], counts[2], counts[3]);
    }
    CHECK(IDirect3DDevice9_SetDepthStencilSurface(device, NULL));
    IDirect3DSurface9_Release(readback);
    IDirect3DSurface9_Release(depth);
    IDirect3DSurface9_Release(depth_target);
    IDirect3DSurface9_Release(color);
}

int main(int argc, char **argv)
{
    IDirect3DDevice9 *device;

    if (argc != 2)
    {
        fprintf(stderr, "probe9 <warp|d3dadapter9.so>\n");
        return 2;
    }
    device = open_device(argv[1]);
    CHECK(IDirect3DDevice9_SetFVF(device, D3DFVF_XYZRHW | D3DFVF_DIFFUSE));
    CHECK(IDirect3DDevice9_SetRenderState(device, D3DRS_CULLMODE, D3DCULL_NONE));
    CHECK(IDirect3DDevice9_SetRenderState(device, D3DRS_LIGHTING, FALSE));
    CHECK(IDirect3DDevice9_SetRenderState(device, D3DRS_ZFUNC, D3DCMP_LESS));
    CHECK(IDirect3DDevice9_SetRenderState(device, D3DRS_ZWRITEENABLE, TRUE));
    measure(device, "equal", WIDTH, HEIGHT);
    measure(device, "narrow", 64, HEIGHT);
    measure(device, "short", WIDTH, 32);
    measure(device, "small", 64, 32);
    measure(device, "bioshock", 64, 48);
    measure(device, "large", 96, 48);
    IDirect3DDevice9_Release(device);
    return 0;
}
