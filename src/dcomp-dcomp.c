/*
 * Copyright 2026 Hangover Android contributors
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */

#define COBJMACROS
#include "initguid.h"
#include "d3d11_1.h"
#include "dxgi1_3.h"
#include "dcomp.h"
#include "wine/test.h"

static HRESULT (WINAPI *pDCompositionCreateDevice)(IDXGIDevice *dxgi_device, REFIID iid, void **device);
static HRESULT (WINAPI *pDCompositionCreateDevice2)(IUnknown *rendering_device, REFIID iid, void **device);
static HRESULT (WINAPI *pDCompositionCreateDevice3)(IUnknown *rendering_device, REFIID iid, void **device);
static HRESULT (WINAPI *pDCompositionCreateSurfaceHandle)(DWORD access, SECURITY_ATTRIBUTES *security, HANDLE *handle);

static ID3D11Device *create_d3d11_device(void)
{
    static const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_10_0;
    ID3D11Device *device;

    if (SUCCEEDED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            &level, 1, D3D11_SDK_VERSION, &device, NULL, NULL)))
        return device;
    if (SUCCEEDED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            &level, 1, D3D11_SDK_VERSION, &device, NULL, NULL)))
        return device;
    return NULL;
}

static IDXGIFactory2 *get_factory(ID3D11Device *device)
{
    IDXGIFactory2 *factory = NULL;
    IDXGIAdapter *adapter;
    IDXGIDevice *dxgi_device;
    HRESULT hr;

    hr = ID3D11Device_QueryInterface(device, &IID_IDXGIDevice, (void **)&dxgi_device);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDXGIDevice_GetAdapter(dxgi_device, &adapter);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDXGIAdapter_GetParent(adapter, &IID_IDXGIFactory2, (void **)&factory);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    IDXGIAdapter_Release(adapter);
    IDXGIDevice_Release(dxgi_device);
    return factory;
}

static void flush_events(void)
{
    DWORD end = GetTickCount() + 100;
    MSG msg;

    while (GetTickCount() < end)
    {
        while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE))
            DispatchMessageA(&msg);
        Sleep(10);
    }
}

static HWND create_window(void)
{
    HWND hwnd = CreateWindowA("static", "dcomp_test", WS_POPUP | WS_VISIBLE, 100, 100, 200, 200,
            NULL, NULL, NULL, NULL);
    ok(!!hwnd, "Failed to create a window.\n");
    flush_events();
    return hwnd;
}

/* Composition happens outside of the window's DC on Windows, so read the screen. */
static COLORREF get_screen_color(HWND hwnd, int x, int y)
{
    POINT point = {x, y};
    COLORREF color;
    HDC dc;

    flush_events();
    ClientToScreen(hwnd, &point);
    dc = GetDC(NULL);
    color = GetPixel(dc, point.x, point.y);
    ReleaseDC(NULL, dc);
    return color;
}

static void test_create_device(void)
{
    IDCompositionDesktopDevice *desktop_device;
    IDCompositionDevice3 *device3;
    IDCompositionDevice2 *device2;
    IDCompositionDevice *device;
    ID3D11Device *d3d11_device;
    IDXGIDevice *dxgi_device;
    IUnknown *unknown;
    HRESULT hr;

    if (!(d3d11_device = create_d3d11_device()))
    {
        skip("Failed to create a D3D11 device.\n");
        return;
    }
    hr = ID3D11Device_QueryInterface(d3d11_device, &IID_IDXGIDevice, (void **)&dxgi_device);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);

    hr = pDCompositionCreateDevice(NULL, &IID_IDCompositionDevice, (void **)&device);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    IDCompositionDevice_Release(device);

    hr = pDCompositionCreateDevice(dxgi_device, &IID_IDCompositionDevice, (void **)&device);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionDevice_QueryInterface(device, &IID_IUnknown, (void **)&unknown);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    ok(unknown == (IUnknown *)device, "Got unexpected interface %p.\n", unknown);
    IUnknown_Release(unknown);
    IDCompositionDevice_Release(device);

    if (!pDCompositionCreateDevice2)
    {
        win_skip("DCompositionCreateDevice2() is not available.\n");
        goto done;
    }

    hr = pDCompositionCreateDevice2((IUnknown *)dxgi_device, &IID_IDCompositionDesktopDevice,
            (void **)&desktop_device);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionDesktopDevice_QueryInterface(desktop_device, &IID_IDCompositionDevice2, (void **)&device2);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    ok(device2 == (IDCompositionDevice2 *)desktop_device, "Got unexpected interface %p.\n", device2);
    IDCompositionDevice2_Release(device2);
    IDCompositionDesktopDevice_Release(desktop_device);

    if (!pDCompositionCreateDevice3)
    {
        win_skip("DCompositionCreateDevice3() is not available.\n");
        goto done;
    }

    /* This is what Chromium does. */
    hr = pDCompositionCreateDevice3((IUnknown *)dxgi_device, &IID_IDCompositionDesktopDevice,
            (void **)&desktop_device);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionDesktopDevice_QueryInterface(desktop_device, &IID_IDCompositionDevice3, (void **)&device3);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionDevice3_QueryInterface(device3, &IID_IDCompositionDesktopDevice, (void **)&unknown);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    ok(unknown == (IUnknown *)desktop_device, "Got unexpected interface %p.\n", unknown);
    IUnknown_Release(unknown);
    IDCompositionDevice3_Release(device3);
    IDCompositionDesktopDevice_Release(desktop_device);

done:
    IDXGIDevice_Release(dxgi_device);
    ID3D11Device_Release(d3d11_device);
}

static void test_target(void)
{
    IDCompositionTarget *target, *target2, *target3;
    IDCompositionVisual2 *visual, *visual2;
    IDCompositionDesktopDevice *device;
    HWND hwnd;
    HRESULT hr;

    if (!pDCompositionCreateDevice2)
    {
        win_skip("DCompositionCreateDevice2() is not available.\n");
        return;
    }

    hr = pDCompositionCreateDevice2(NULL, &IID_IDCompositionDesktopDevice, (void **)&device);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hwnd = create_window();

    hr = IDCompositionDesktopDevice_CreateTargetForHwnd(device, hwnd, TRUE, &target);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionDesktopDevice_CreateTargetForHwnd(device, hwnd, TRUE, &target2);
    ok(hr == DCOMPOSITION_ERROR_WINDOW_ALREADY_COMPOSED, "Got hr %#lx.\n", hr);
    hr = IDCompositionDesktopDevice_CreateTargetForHwnd(device, hwnd, FALSE, &target2);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);

    hr = IDCompositionDesktopDevice_CreateVisual(device, &visual);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionDesktopDevice_CreateVisual(device, &visual2);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);

    hr = IDCompositionTarget_SetRoot(target, (IDCompositionVisual *)visual);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionTarget_SetRoot(target, (IDCompositionVisual *)visual);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    /* A visual can only be in one tree. */
    hr = IDCompositionTarget_SetRoot(target2, (IDCompositionVisual *)visual);
    ok(hr == E_INVALIDARG, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_AddVisual(visual2, (IDCompositionVisual *)visual, FALSE, NULL);
    ok(hr == E_INVALIDARG, "Got hr %#lx.\n", hr);

    hr = IDCompositionTarget_SetRoot(target, NULL);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionTarget_SetRoot(target2, (IDCompositionVisual *)visual);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);

    /* The target is gone after the last reference is released. */
    IDCompositionTarget_Release(target);
    hr = IDCompositionDesktopDevice_CreateTargetForHwnd(device, hwnd, TRUE, &target3);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    IDCompositionTarget_Release(target3);

    hr = IDCompositionDesktopDevice_Commit(device);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);

    IDCompositionTarget_Release(target2);
    IDCompositionVisual2_Release(visual2);
    IDCompositionVisual2_Release(visual);
    IDCompositionDesktopDevice_Release(device);
    DestroyWindow(hwnd);
}

static void test_visual_tree(void)
{
    IDCompositionVisual2 *root, *child, *child2;
    IDCompositionDesktopDevice *device;
    IDCompositionVisual3 *visual3;
    HRESULT hr;
    ULONG ref;

    if (!pDCompositionCreateDevice2)
    {
        win_skip("DCompositionCreateDevice2() is not available.\n");
        return;
    }

    hr = pDCompositionCreateDevice2(NULL, &IID_IDCompositionDesktopDevice, (void **)&device);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionDesktopDevice_CreateVisual(device, &root);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionDesktopDevice_CreateVisual(device, &child);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionDesktopDevice_CreateVisual(device, &child2);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);

    /* Chromium casts every visual to IDCompositionVisual3. */
    hr = IDCompositionVisual2_QueryInterface(root, &IID_IDCompositionVisual3, (void **)&visual3);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual3_SetOpacity(visual3, 1.0f);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual3_SetVisible(visual3, TRUE);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    IDCompositionVisual3_Release(visual3);

    hr = IDCompositionVisual2_AddVisual(root, (IDCompositionVisual *)child, FALSE, NULL);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_AddVisual(root, (IDCompositionVisual *)child, FALSE, NULL);
    ok(hr == E_INVALIDARG, "Got hr %#lx.\n", hr);
    /* A visual can't contain itself. Native only checks for direct children. */
    hr = IDCompositionVisual2_AddVisual(child, (IDCompositionVisual *)child, FALSE, NULL);
    ok(hr == E_INVALIDARG, "Got hr %#lx.\n", hr);
    /* The reference visual must be a child. */
    hr = IDCompositionVisual2_AddVisual(root, (IDCompositionVisual *)child2, TRUE, (IDCompositionVisual *)root);
    ok(hr == E_INVALIDARG, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_AddVisual(root, (IDCompositionVisual *)child2, TRUE, (IDCompositionVisual *)child);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);

    hr = IDCompositionVisual2_RemoveVisual(root, (IDCompositionVisual *)child);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_RemoveVisual(root, (IDCompositionVisual *)child);
    ok(hr == E_INVALIDARG, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_RemoveAllVisuals(root);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);

    /* The parent keeps its children alive, native doesn't use the public refcount for that. */
    hr = IDCompositionVisual2_AddVisual(root, (IDCompositionVisual *)child, FALSE, NULL);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    IDCompositionVisual2_AddRef(child);
    ref = IDCompositionVisual2_Release(child);
    todo_wine ok(ref == 1, "Got refcount %lu.\n", ref);
    IDCompositionVisual2_Release(root);
    ref = IDCompositionVisual2_Release(child);
    ok(!ref, "Got refcount %lu.\n", ref);
    IDCompositionVisual2_Release(child2);

    IDCompositionDesktopDevice_Release(device);
}

static void fill_swapchain(ID3D11Device *device, IDXGISwapChain1 *swapchain, const float *color)
{
    ID3D11RenderTargetView *rtv;
    ID3D11DeviceContext *context;
    ID3D11Texture2D *buffer;
    HRESULT hr;

    hr = IDXGISwapChain1_GetBuffer(swapchain, 0, &IID_ID3D11Texture2D, (void **)&buffer);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)buffer, NULL, &rtv);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    ID3D11Device_GetImmediateContext(device, &context);
    ID3D11DeviceContext_ClearRenderTargetView(context, rtv, color);
    ID3D11DeviceContext_Release(context);
    ID3D11RenderTargetView_Release(rtv);
    ID3D11Texture2D_Release(buffer);
}

static void test_swapchain_content(BOOL chromium_window)
{
    static const float red[] = {1.0f, 0.0f, 0.0f, 1.0f}, blue[] = {0.0f, 0.0f, 1.0f, 1.0f};
    IDCompositionDesktopDevice *device;
    DXGI_SWAP_CHAIN_DESC1 desc = {0};
    IDCompositionVisual2 *visual;
    IDCompositionTarget *target;
    IDXGISwapChain1 *swapchain;
    ID3D11Device *d3d11_device;
    IDXGIFactory2 *factory;
    IDXGIDevice *dxgi_device;
    HWND hwnd, parent = NULL, window;
    COLORREF color;
    HRESULT hr;

    if (!pDCompositionCreateDevice3)
    {
        win_skip("DCompositionCreateDevice3() is not available.\n");
        return;
    }
    if (!(d3d11_device = create_d3d11_device()))
    {
        skip("Failed to create a D3D11 device.\n");
        return;
    }

    if (chromium_window)
    {
        /* Chromium presents to a child window with these styles. */
        parent = create_window();
        hwnd = CreateWindowExA(WS_EX_NOPARENTNOTIFY | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOREDIRECTIONBITMAP,
                "static", NULL, WS_CHILD | WS_DISABLED | WS_VISIBLE, 0, 0, 200, 200, parent, NULL, NULL, NULL);
        if (!hwnd)
        {
            /* Native needs a manifest that supports Windows 8. */
            win_skip("Layered child windows are not available.\n");
            DestroyWindow(parent);
            ID3D11Device_Release(d3d11_device);
            return;
        }
        flush_events();
    }
    else
    {
        hwnd = create_window();
    }

    factory = get_factory(d3d11_device);

    desc.Width = 64;
    desc.Height = 64;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

    desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    hr = IDXGIFactory2_CreateSwapChainForComposition(factory, (IUnknown *)d3d11_device, &desc, NULL, &swapchain);
    ok(hr == DXGI_ERROR_INVALID_CALL, "Got hr %#lx.\n", hr);
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;

    hr = IDXGIFactory2_CreateSwapChainForComposition(factory, (IUnknown *)d3d11_device, &desc, NULL, &swapchain);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDXGISwapChain1_GetHwnd(swapchain, &window);
    ok(hr == DXGI_ERROR_INVALID_CALL, "Got hr %#lx.\n", hr);

    hr = ID3D11Device_QueryInterface(d3d11_device, &IID_IDXGIDevice, (void **)&dxgi_device);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = pDCompositionCreateDevice3((IUnknown *)dxgi_device, &IID_IDCompositionDesktopDevice, (void **)&device);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    IDXGIDevice_Release(dxgi_device);

    hr = IDCompositionDesktopDevice_CreateTargetForHwnd(device, hwnd, TRUE, &target);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionDesktopDevice_CreateVisual(device, &visual);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);

    /* Present before the swapchain is used, like Chromium does on its first frame. */
    fill_swapchain(d3d11_device, swapchain, red);
    hr = IDXGISwapChain1_Present(swapchain, 0, 0);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);

    hr = IDCompositionVisual2_SetContent(visual, (IUnknown *)swapchain);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionTarget_SetRoot(target, (IDCompositionVisual *)visual);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionDesktopDevice_Commit(device);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionDesktopDevice_WaitForCommitCompletion(device);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);

    color = get_screen_color(hwnd, 10, 10);
    ok(color == RGB(0xff, 0, 0), "Got color %#lx.\n", color);

    /* Painting the window doesn't hide the composed image. */
    InvalidateRect(parent ? parent : hwnd, NULL, TRUE);
    UpdateWindow(parent ? parent : hwnd);
    color = get_screen_color(hwnd, 10, 10);
    ok(color == RGB(0xff, 0, 0), "Got color %#lx.\n", color);

    /* A present shows up without committing. */
    fill_swapchain(d3d11_device, swapchain, blue);
    hr = IDXGISwapChain1_Present(swapchain, 0, 0);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    color = get_screen_color(hwnd, 10, 10);
    ok(color == RGB(0, 0, 0xff), "Got color %#lx.\n", color);

    /* Move the visual. */
    hr = IDCompositionVisual2_SetOffsetX(visual, 100.0f);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionDesktopDevice_Commit(device);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    color = get_screen_color(hwnd, 110, 10);
    ok(color == RGB(0, 0, 0xff), "Got color %#lx.\n", color);

    IDCompositionVisual2_Release(visual);
    IDCompositionTarget_Release(target);
    IDCompositionDesktopDevice_Release(device);
    IDXGISwapChain1_Release(swapchain);
    IDXGIFactory2_Release(factory);
    ID3D11Device_Release(d3d11_device);
    DestroyWindow(hwnd);
    if (parent)
        DestroyWindow(parent);
}

static void test_transparent_content(void)
{
    static const float transparent[] = {0.0f, 0.0f, 0.0f, 0.0f};
    IDCompositionDesktopDevice *device;
    DXGI_SWAP_CHAIN_DESC1 desc = {0};
    DXGI_SWAP_CHAIN_DESC old_desc;
    IDCompositionVisual2 *visual;
    IDCompositionTarget *target;
    IDXGISwapChain1 *swapchain;
    ID3D11Device *d3d11_device;
    IDXGIFactory2 *factory;
    COLORREF color, expected;
    HWND hwnd;
    HRESULT hr;

    if (!pDCompositionCreateDevice3)
    {
        win_skip("DCompositionCreateDevice3() is not available.\n");
        return;
    }
    if (!(d3d11_device = create_d3d11_device()))
    {
        skip("Failed to create a D3D11 device.\n");
        return;
    }
    factory = get_factory(d3d11_device);

    desc.Width = 64;
    desc.Height = 64;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    hr = IDXGIFactory2_CreateSwapChainForComposition(factory, (IUnknown *)d3d11_device, &desc, NULL, &swapchain);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);

    memset(&desc, 0, sizeof(desc));
    hr = IDXGISwapChain1_GetDesc1(swapchain, &desc);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    ok(desc.AlphaMode == DXGI_ALPHA_MODE_PREMULTIPLIED, "Got alpha mode %#x.\n", desc.AlphaMode);
    hr = IDXGISwapChain1_GetDesc(swapchain, &old_desc);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    ok(!old_desc.OutputWindow, "Got window %p.\n", old_desc.OutputWindow);

    hwnd = create_window();
    expected = get_screen_color(hwnd, 10, 10);

    hr = pDCompositionCreateDevice3(NULL, &IID_IDCompositionDesktopDevice, (void **)&device);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionDesktopDevice_CreateTargetForHwnd(device, hwnd, TRUE, &target);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionDesktopDevice_CreateVisual(device, &visual);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_SetContent(visual, (IUnknown *)swapchain);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionTarget_SetRoot(target, (IDCompositionVisual *)visual);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);

    /* Transparent content shows the window below. */
    fill_swapchain(d3d11_device, swapchain, transparent);
    hr = IDXGISwapChain1_Present(swapchain, 0, 0);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionDesktopDevice_Commit(device);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    color = get_screen_color(hwnd, 10, 10);
    ok(color == expected, "Got color %#lx, expected %#lx.\n", color, expected);

    IDCompositionVisual2_Release(visual);
    IDCompositionTarget_Release(target);
    IDCompositionDesktopDevice_Release(device);
    IDXGISwapChain1_Release(swapchain);
    IDXGIFactory2_Release(factory);
    ID3D11Device_Release(d3d11_device);
    DestroyWindow(hwnd);
}

/* A window with a target and a root visual on a DCompositionCreateDevice3() device. */
struct test_context
{
    ID3D11Device *d3d11_device;
    IDCompositionDesktopDevice *device;
    IDCompositionDevice3 *device3;
    IDCompositionTarget *target;
    IDCompositionVisual2 *root;
    HWND hwnd;
    COLORREF background;
};

static BOOL init_test_context(struct test_context *context)
{
    IDXGIDevice *dxgi_device;
    HRESULT hr;

    memset(context, 0, sizeof(*context));
    if (!pDCompositionCreateDevice3)
    {
        win_skip("DCompositionCreateDevice3() is not available.\n");
        return FALSE;
    }
    if (!(context->d3d11_device = create_d3d11_device()))
    {
        skip("Failed to create a D3D11 device.\n");
        return FALSE;
    }

    context->hwnd = create_window();
    /* A new window shows up on the screen with the next composition on native. */
    Sleep(100);
    context->background = get_screen_color(context->hwnd, 5, 5);

    hr = ID3D11Device_QueryInterface(context->d3d11_device, &IID_IDXGIDevice, (void **)&dxgi_device);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = pDCompositionCreateDevice3((IUnknown *)dxgi_device, &IID_IDCompositionDesktopDevice, (void **)&context->device);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    IDXGIDevice_Release(dxgi_device);
    hr = IDCompositionDesktopDevice_QueryInterface(context->device, &IID_IDCompositionDevice3, (void **)&context->device3);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);

    hr = IDCompositionDesktopDevice_CreateTargetForHwnd(context->device, context->hwnd, TRUE, &context->target);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionDesktopDevice_CreateVisual(context->device, &context->root);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionTarget_SetRoot(context->target, (IDCompositionVisual *)context->root);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    return TRUE;
}

static void release_test_context(struct test_context *context)
{
    IDCompositionVisual2_Release(context->root);
    IDCompositionTarget_Release(context->target);
    IDCompositionDevice3_Release(context->device3);
    IDCompositionDesktopDevice_Release(context->device);
    ID3D11Device_Release(context->d3d11_device);
    DestroyWindow(context->hwnd);
}

static IDCompositionVisual2 *create_child_visual(struct test_context *context, IDCompositionVisual2 *parent)
{
    IDCompositionVisual2 *visual;
    HRESULT hr;

    hr = IDCompositionDesktopDevice_CreateVisual(context->device, &visual);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_AddVisual(parent, (IDCompositionVisual *)visual, FALSE, NULL);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    return visual;
}

static void commit(struct test_context *context)
{
    HRESULT hr;

    hr = IDCompositionDesktopDevice_Commit(context->device);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
}

static void fill_surface(ID3D11Device *d3d11_device, IDCompositionSurface *surface, const RECT *rect, const float *color)
{
    ID3D11DeviceContext *context;
    D3D11_TEXTURE2D_DESC desc;
    ID3D11Texture2D *texture;
    unsigned int width, height, i;
    D3D11_BOX box;
    POINT offset;
    DWORD *data, pixel;
    HRESULT hr;

    hr = IDCompositionSurface_BeginDraw(surface, rect, &IID_ID3D11Texture2D, (void **)&texture, &offset);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    if (FAILED(hr))
        return;
    ID3D11Texture2D_GetDesc(texture, &desc);
    ok(desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM, "Got format %#x.\n", desc.Format);
    width = rect ? rect->right - rect->left : desc.Width;
    height = rect ? rect->bottom - rect->top : desc.Height;

    /* Write the update area, which starts at the offset. */
    pixel = (DWORD)(color[2] * 255.0f + 0.5f) | (DWORD)(color[1] * 255.0f + 0.5f) << 8
            | (DWORD)(color[0] * 255.0f + 0.5f) << 16 | (DWORD)(color[3] * 255.0f + 0.5f) << 24;
    data = malloc(width * height * sizeof(*data));
    for (i = 0; i < width * height; ++i)
        data[i] = pixel;
    box.left = offset.x;
    box.top = offset.y;
    box.front = 0;
    box.right = offset.x + width;
    box.bottom = offset.y + height;
    box.back = 1;
    ID3D11Device_GetImmediateContext(d3d11_device, &context);
    ID3D11DeviceContext_UpdateSubresource(context, (ID3D11Resource *)texture, 0, &box, data, width * sizeof(*data), 0);
    ID3D11DeviceContext_Release(context);
    free(data);
    ID3D11Texture2D_Release(texture);
    hr = IDCompositionSurface_EndDraw(surface);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
}

static IDCompositionSurface *create_solid_surface(struct test_context *context, UINT width, UINT height,
        const float *color)
{
    IDCompositionSurface *surface;
    HRESULT hr;

    hr = IDCompositionDesktopDevice_CreateSurface(context->device, width, height, DXGI_FORMAT_B8G8R8A8_UNORM,
            DXGI_ALPHA_MODE_PREMULTIPLIED, &surface);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    fill_surface(context->d3d11_device, surface, NULL, color);
    return surface;
}

static BOOL compare_color(COLORREF c1, COLORREF c2, unsigned int max_diff)
{
    return abs((int)GetRValue(c1) - (int)GetRValue(c2)) <= max_diff
            && abs((int)GetGValue(c1) - (int)GetGValue(c2)) <= max_diff
            && abs((int)GetBValue(c1) - (int)GetBValue(c2)) <= max_diff;
}

#define check_color(a, b, c, d, e) check_color_(__LINE__, a, b, c, d, e)
static void check_color_(unsigned int line, HWND hwnd, int x, int y, COLORREF expected, unsigned int max_diff)
{
    COLORREF color = get_screen_color(hwnd, x, y);

    ok_(__FILE__, line)(compare_color(color, expected, max_diff),
            "Got color %#lx at (%d, %d), expected %#lx.\n", color, x, y, expected);
}

static const float red[] = {1.0f, 0.0f, 0.0f, 1.0f};
static const float green[] = {0.0f, 1.0f, 0.0f, 1.0f};
static const float blue[] = {0.0f, 0.0f, 1.0f, 1.0f};

static void test_surface(void)
{
    IDCompositionVirtualSurface *virtual_surface;
    struct test_context context;
    IDCompositionSurface *surface;
    IDXGISurface *dxgi_surface;
    ID3D11Texture2D *texture;
    IUnknown *unknown;
    POINT offset;
    RECT rect;
    HRESULT hr;

    if (!init_test_context(&context))
        return;

    hr = IDCompositionDesktopDevice_CreateSurface(context.device, 64, 64, DXGI_FORMAT_B8G8R8A8_UNORM,
            DXGI_ALPHA_MODE_STRAIGHT, &surface);
    ok(hr == E_INVALIDARG, "Got hr %#lx.\n", hr);
    hr = IDCompositionDesktopDevice_CreateSurface(context.device, 64, 64, DXGI_FORMAT_R32G32B32A32_FLOAT,
            DXGI_ALPHA_MODE_IGNORE, &surface);
    ok(hr == E_INVALIDARG, "Got hr %#lx.\n", hr);
    hr = IDCompositionDesktopDevice_CreateSurface(context.device, 0, 64, DXGI_FORMAT_B8G8R8A8_UNORM,
            DXGI_ALPHA_MODE_IGNORE, &surface);
    ok(hr == E_INVALIDARG, "Got hr %#lx.\n", hr);

    /* Chromium's solid color surfaces. */
    hr = IDCompositionDesktopDevice_CreateSurface(context.device, 64, 64, DXGI_FORMAT_B8G8R8A8_UNORM,
            DXGI_ALPHA_MODE_IGNORE, &surface);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionSurface_QueryInterface(surface, &IID_IDCompositionVirtualSurface, (void **)&unknown);
    ok(hr == E_NOINTERFACE, "Got hr %#lx.\n", hr);

    hr = IDCompositionSurface_EndDraw(surface);
    ok(hr == DCOMPOSITION_ERROR_SURFACE_NOT_BEING_RENDERED, "Got hr %#lx.\n", hr);
    SetRect(&rect, 0, 0, 65, 64);
    hr = IDCompositionSurface_BeginDraw(surface, &rect, &IID_ID3D11Texture2D, (void **)&texture, &offset);
    ok(hr == E_INVALIDARG, "Got hr %#lx.\n", hr);
    hr = IDCompositionSurface_BeginDraw(surface, NULL, &IID_IDXGISurface, (void **)&dxgi_surface, &offset);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionSurface_BeginDraw(surface, NULL, &IID_ID3D11Texture2D, (void **)&texture, &offset);
    todo_wine ok(hr == S_OK, "Got hr %#lx.\n", hr);
    if (SUCCEEDED(hr))
        ID3D11Texture2D_Release(texture);
    hr = IDCompositionSurface_SuspendDraw(surface);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionSurface_ResumeDraw(surface);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionSurface_EndDraw(surface);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    IDXGISurface_Release(dxgi_surface);

    fill_surface(context.d3d11_device, surface, NULL, red);
    SetRect(&rect, 32, 0, 64, 64);
    fill_surface(context.d3d11_device, surface, &rect, green);

    hr = IDCompositionVisual2_SetContent(context.root, (IUnknown *)surface);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    check_color(context.hwnd, 10, 10, RGB(0xff, 0, 0), 0);
    check_color(context.hwnd, 40, 10, RGB(0, 0xff, 0), 0);
    /* Screen readback may round a mid-tone by one step (the window DC still
     * contains the exact background). This point is outside the surface. */
    check_color(context.hwnd, 70, 10, context.background, 1);

    /* Scroll the right half to the left. */
    SetRect(&rect, 32, 0, 64, 32);
    hr = IDCompositionSurface_Scroll(surface, &rect, NULL, -32, 0);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    check_color(context.hwnd, 10, 10, RGB(0, 0xff, 0), 0);
    check_color(context.hwnd, 10, 40, RGB(0xff, 0, 0), 0);

    IDCompositionSurface_Release(surface);

    /* Virtual surfaces. */
    hr = IDCompositionDesktopDevice_CreateVirtualSurface(context.device, 1u << 20, 1u << 20,
            DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_PREMULTIPLIED, &virtual_surface);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    SetRect(&rect, 100000, 100000, 100064, 100064);
    fill_surface(context.d3d11_device, (IDCompositionSurface *)virtual_surface, &rect, blue);
    SetRect(&rect, 100064, 100000, 100128, 100064);
    fill_surface(context.d3d11_device, (IDCompositionSurface *)virtual_surface, &rect, red);
    hr = IDCompositionVisual2_SetContent(context.root, (IUnknown *)virtual_surface);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_SetOffsetX(context.root, -100000.0f + 20.0f);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_SetOffsetY(context.root, -100000.0f + 20.0f);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    check_color(context.hwnd, 10, 10, context.background, 0);
    check_color(context.hwnd, 30, 30, RGB(0, 0, 0xff), 0);
    check_color(context.hwnd, 100, 30, RGB(0xff, 0, 0), 0);

    /* Trimming drops what isn't in the rectangles. */
    SetRect(&rect, 100000, 100000, 100064, 100064);
    hr = IDCompositionVirtualSurface_Trim(virtual_surface, &rect, 1);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    check_color(context.hwnd, 30, 30, RGB(0, 0, 0xff), 0);
    check_color(context.hwnd, 100, 30, context.background, 0);

    /* So does shrinking. */
    hr = IDCompositionVirtualSurface_Resize(virtual_surface, 100032, 100032);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    check_color(context.hwnd, 30, 30, RGB(0, 0, 0xff), 0);
    check_color(context.hwnd, 60, 60, context.background, 0);

    IDCompositionVirtualSurface_Release(virtual_surface);
    release_test_context(&context);
}

static void test_transforms(void)
{
    static const D2D_MATRIX_3X2_F scale = {{{50.0f, 0.0f, 0.0f, 30.0f, 0.0f, 0.0f}}};
    IDCompositionTranslateTransform *translate;
    IDCompositionRotateTransform *rotate;
    IDCompositionScaleTransform *scale_transform;
    IDCompositionTransform *group, *transforms[2];
    IDCompositionRotateTransform3D *rotate3d;
    struct test_context context;
    IDCompositionSurface *solid, *surface;
    IDCompositionVisual2 *visual;
    IDCompositionVisual3 *visual3;
    D2D_MATRIX_4X4_F m4;
    IUnknown *unknown;
    HRESULT hr;

    if (!init_test_context(&context))
        return;

    /* A 1x1 surface stretched by the transform, like Chromium's solid colors. */
    solid = create_solid_surface(&context, 1, 1, red);
    visual = create_child_visual(&context, context.root);
    hr = IDCompositionVisual2_SetContent(visual, (IUnknown *)solid);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_SetTransform(visual, &scale);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_SetOffsetX(visual, 20.0f);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_SetOffsetY(visual, 20.0f);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_SetBitmapInterpolationMode(context.root, DCOMPOSITION_BITMAP_INTERPOLATION_MODE_LINEAR);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    check_color(context.hwnd, 21, 21, RGB(0xff, 0, 0), 0);
    check_color(context.hwnd, 68, 48, RGB(0xff, 0, 0), 0);
    check_color(context.hwnd, 72, 30, context.background, 0);
    check_color(context.hwnd, 30, 52, context.background, 0);
    IDCompositionVisual2_RemoveVisual(context.root, (IDCompositionVisual *)visual);
    IDCompositionVisual2_Release(visual);

    /* Transform objects: scale by 2 then move by (20, 10). */
    surface = create_solid_surface(&context, 32, 16, green);
    visual = create_child_visual(&context, context.root);
    hr = IDCompositionVisual2_SetContent(visual, (IUnknown *)surface);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionDesktopDevice_CreateScaleTransform(context.device, &scale_transform);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionScaleTransform_QueryInterface(scale_transform, &IID_IDCompositionTransform3D, (void **)&unknown);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    IUnknown_Release(unknown);
    hr = IDCompositionScaleTransform_QueryInterface(scale_transform, &IID_IDCompositionEffect, (void **)&unknown);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    IUnknown_Release(unknown);
    hr = IDCompositionScaleTransform_QueryInterface(scale_transform, &IID_IDCompositionRotateTransform, (void **)&unknown);
    ok(hr == E_NOINTERFACE, "Got hr %#lx.\n", hr);
    IDCompositionScaleTransform_SetScaleX(scale_transform, 2.0f);
    IDCompositionScaleTransform_SetScaleY(scale_transform, 2.0f);
    hr = IDCompositionDesktopDevice_CreateTranslateTransform(context.device, &translate);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    IDCompositionTranslateTransform_SetOffsetX(translate, 20.0f);
    IDCompositionTranslateTransform_SetOffsetY(translate, 10.0f);
    transforms[0] = (IDCompositionTransform *)scale_transform;
    transforms[1] = (IDCompositionTransform *)translate;
    hr = IDCompositionDesktopDevice_CreateTransformGroup(context.device, transforms, 0, &group);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    IDCompositionTransform_Release(group);
    hr = IDCompositionDesktopDevice_CreateTransformGroup(context.device, transforms, 2, &group);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_SetTransform_1(visual, group);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    check_color(context.hwnd, 21, 11, RGB(0, 0xff, 0), 0);
    check_color(context.hwnd, 83, 41, RGB(0, 0xff, 0), 0);
    check_color(context.hwnd, 86, 20, context.background, 0);
    check_color(context.hwnd, 30, 44, context.background, 0);

    /* Objects stay live: changing the translation moves the visual. */
    IDCompositionTranslateTransform_SetOffsetX(translate, 100.0f);
    commit(&context);
    check_color(context.hwnd, 30, 20, context.background, 0);
    check_color(context.hwnd, 110, 20, RGB(0, 0xff, 0), 0);

    /* Rotate by 90 degrees clockwise around the origin, then move right. */
    hr = IDCompositionDesktopDevice_CreateRotateTransform(context.device, &rotate);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    IDCompositionRotateTransform_SetAngle(rotate, 90.0f);
    hr = IDCompositionVisual2_SetTransform_1(visual, (IDCompositionTransform *)rotate);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_SetOffsetX(visual, 100.0f);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    /* (x, y) goes to (100 - y, x): x in [84, 100], y in [0, 32]. */
    check_color(context.hwnd, 92, 28, RGB(0, 0xff, 0), 0);
    check_color(context.hwnd, 92, 36, context.background, 0);
    check_color(context.hwnd, 104, 10, context.background, 0);
    check_color(context.hwnd, 80, 10, context.background, 0);

    /* The same rotation as a 3D transform around the Z axis. */
    hr = IDCompositionDesktopDevice_CreateRotateTransform3D(context.device, &rotate3d);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    IDCompositionRotateTransform3D_SetAngle(rotate3d, 90.0f);
    hr = IDCompositionVisual2_SetTransform_1(visual, (IDCompositionTransform *)rotate3d);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_QueryInterface(visual, &IID_IDCompositionVisual3, (void **)&visual3);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual3_SetTransform3DObject(visual3, (IDCompositionTransform3D *)rotate3d);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    check_color(context.hwnd, 92, 28, RGB(0, 0xff, 0), 0);
    check_color(context.hwnd, 92, 36, context.background, 0);

    /* A 4x4 matrix scaling by 3 in x. */
    memset(&m4, 0, sizeof(m4));
    m4._11 = 3.0f;
    m4._22 = m4._33 = m4._44 = 1.0f;
    hr = IDCompositionVisual3_SetTransform3D(visual3, &m4);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual3_SetOffsetX(visual3, 0.0f);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    check_color(context.hwnd, 94, 10, RGB(0, 0xff, 0), 0);
    check_color(context.hwnd, 98, 10, context.background, 0);

    /* Perspective: w grows with x, so the far side gets smaller. */
    memset(&m4, 0, sizeof(m4));
    m4._11 = m4._22 = m4._33 = m4._44 = 1.0f;
    m4._14 = 0.01f;
    hr = IDCompositionVisual3_SetTransform3D(visual3, &m4);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    /* x = 31 maps to 31 / 1.31 = 23.7. */
    check_color(context.hwnd, 22, 5, RGB(0, 0xff, 0), 0);
    check_color(context.hwnd, 26, 5, context.background, 0);

    IDCompositionVisual3_Release(visual3);
    IDCompositionRotateTransform3D_Release(rotate3d);
    IDCompositionRotateTransform_Release(rotate);
    IDCompositionTransform_Release(group);
    IDCompositionTranslateTransform_Release(translate);
    IDCompositionScaleTransform_Release(scale_transform);
    IDCompositionVisual2_Release(visual);
    IDCompositionSurface_Release(surface);
    IDCompositionSurface_Release(solid);
    release_test_context(&context);
}

static void test_clips(void)
{
    static const D2D_MATRIX_3X2_F scale2 = {{{2.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.0f}}};
    static const D2D_RECT_F clip_rect = {0.0f, 0.0f, 20.0f, 20.0f};
    IDCompositionRectangleClip *clip;
    struct test_context context;
    IDCompositionSurface *surface;
    IDCompositionVisual2 *visual;
    HRESULT hr;

    if (!init_test_context(&context))
        return;

    surface = create_solid_surface(&context, 100, 100, green);
    visual = create_child_visual(&context, context.root);
    hr = IDCompositionVisual2_SetContent(visual, (IUnknown *)surface);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);

    /* The clip is transformed with the visual. */
    hr = IDCompositionVisual2_SetTransform(visual, &scale2);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_SetClip(visual, &clip_rect);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    check_color(context.hwnd, 38, 38, RGB(0, 0xff, 0), 0);
    check_color(context.hwnd, 42, 30, context.background, 0);
    check_color(context.hwnd, 10, 42, context.background, 0);
    hr = IDCompositionVisual2_SetTransform_1(visual, NULL);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);

    /* Rounded corners. */
    hr = IDCompositionDesktopDevice_CreateRectangleClip(context.device, &clip);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    IDCompositionRectangleClip_SetLeft(clip, 10.0f);
    IDCompositionRectangleClip_SetTop(clip, 10.0f);
    IDCompositionRectangleClip_SetRight(clip, 90.0f);
    IDCompositionRectangleClip_SetBottom(clip, 90.0f);
    hr = IDCompositionRectangleClip_SetTopLeftRadiusX(clip, -1.0f);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    IDCompositionRectangleClip_SetTopLeftRadiusX(clip, 30.0f);
    IDCompositionRectangleClip_SetTopLeftRadiusY(clip, 30.0f);
    hr = IDCompositionVisual2_SetClip_1(visual, (IDCompositionClip *)clip);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    check_color(context.hwnd, 12, 12, context.background, 0);
    check_color(context.hwnd, 25, 25, RGB(0, 0xff, 0), 0);
    check_color(context.hwnd, 50, 12, RGB(0, 0xff, 0), 0);
    check_color(context.hwnd, 12, 50, RGB(0, 0xff, 0), 0);
    /* The other corners are square. */
    check_color(context.hwnd, 88, 11, RGB(0, 0xff, 0), 0);
    check_color(context.hwnd, 88, 88, RGB(0, 0xff, 0), 0);
    check_color(context.hwnd, 92, 50, context.background, 0);

    IDCompositionRectangleClip_Release(clip);
    IDCompositionVisual2_Release(visual);
    IDCompositionSurface_Release(surface);
    release_test_context(&context);
}

static void test_opacity(void)
{
    IDCompositionVisual2 *layer, *child1, *child2;
    IDCompositionEffectGroup *effect_group;
    IDCompositionSurface *base, *top;
    struct test_context context;
    IDCompositionVisual3 *visual3;
    HRESULT hr;

    if (!init_test_context(&context))
        return;

    base = create_solid_surface(&context, 100, 100, blue);
    top = create_solid_surface(&context, 50, 50, red);
    hr = IDCompositionVisual2_SetContent(context.root, (IUnknown *)base);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);

    /* Two red children at the same place in a half transparent visual. */
    layer = create_child_visual(&context, context.root);
    child1 = create_child_visual(&context, layer);
    child2 = create_child_visual(&context, layer);
    IDCompositionVisual2_SetContent(child1, (IUnknown *)top);
    IDCompositionVisual2_SetContent(child2, (IUnknown *)top);
    hr = IDCompositionVisual2_QueryInterface(layer, &IID_IDCompositionVisual3, (void **)&visual3);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual3_SetOpacity(visual3, 0.5f);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);

    /* The layer is blended as a whole... */
    commit(&context);
    check_color(context.hwnd, 10, 10, RGB(0x80, 0, 0x7f), 2);
    check_color(context.hwnd, 70, 70, RGB(0, 0, 0xff), 0);

    /* ...but with MULTIPLY, each child is blended by itself. */
    hr = IDCompositionVisual2_SetOpacityMode(layer, DCOMPOSITION_OPACITY_MODE_MULTIPLY);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    check_color(context.hwnd, 10, 10, RGB(0xbf, 0, 0x40), 2);

    hr = IDCompositionVisual2_SetOpacityMode(layer, 5);
    ok(hr == E_INVALIDARG, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual3_SetOpacity(visual3, 1.0f);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);

    /* The opacity of an effect group. */
    hr = IDCompositionDesktopDevice_CreateEffectGroup(context.device, &effect_group);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionEffectGroup_SetOpacity(effect_group, 0.25f);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_SetEffect(child2, (IDCompositionEffect *)effect_group);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_RemoveVisual(layer, (IDCompositionVisual *)child1);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    check_color(context.hwnd, 10, 10, RGB(0x40, 0, 0xbf), 2);

    /* Hidden visuals aren't drawn. */
    hr = IDCompositionVisual3_SetVisible(visual3, FALSE);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    check_color(context.hwnd, 10, 10, RGB(0, 0, 0xff), 0);

    IDCompositionEffectGroup_Release(effect_group);
    IDCompositionVisual3_Release(visual3);
    IDCompositionVisual2_Release(child2);
    IDCompositionVisual2_Release(child1);
    IDCompositionVisual2_Release(layer);
    IDCompositionSurface_Release(top);
    IDCompositionSurface_Release(base);
    release_test_context(&context);
}

static void test_animation(void)
{
    IDCompositionAnimation *animation;
    IDCompositionSurface *surface;
    struct test_context context;
    IDCompositionVisual2 *visual;
    HRESULT hr;

    if (!init_test_context(&context))
        return;

    hr = IDCompositionDesktopDevice_CreateAnimation(context.device, &animation);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionAnimation_AddRepeat(animation, 1.0, 2.0);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionAnimation_AddCubic(animation, 1.0, 0.0f, 0.0f, 0.0f, 0.0f);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionAnimation_AddCubic(animation, 0.5, 0.0f, 0.0f, 0.0f, 0.0f);
    ok(hr == E_INVALIDARG, "Got hr %#lx.\n", hr);
    hr = IDCompositionAnimation_Reset(animation);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);

    /* Move from 0 to 100 in 0.3 seconds, then stay. */
    hr = IDCompositionAnimation_AddCubic(animation, 0.0, 0.0f, 100.0f / 0.3f, 0.0f, 0.0f);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionAnimation_End(animation, 0.3, 100.0f);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionAnimation_AddCubic(animation, 0.4, 0.0f, 0.0f, 0.0f, 0.0f);
    ok(hr == E_INVALIDARG, "Got hr %#lx.\n", hr);

    surface = create_solid_surface(&context, 20, 20, red);
    visual = create_child_visual(&context, context.root);
    IDCompositionVisual2_SetContent(visual, (IUnknown *)surface);
    hr = IDCompositionVisual2_SetOffsetX_1(visual, animation);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_SetOffsetX_1(visual, NULL);
    ok(hr == E_INVALIDARG, "Got hr %#lx.\n", hr);
    commit(&context);

    /* Nothing presents or commits; the compositor keeps animating by itself. */
    Sleep(600);
    check_color(context.hwnd, 105, 10, RGB(0xff, 0, 0), 0);
    check_color(context.hwnd, 10, 10, context.background, 0);

    /* Setting a value stops the animation. */
    hr = IDCompositionVisual2_SetOffsetX(visual, 50.0f);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    check_color(context.hwnd, 55, 10, RGB(0xff, 0, 0), 0);

    IDCompositionAnimation_Release(animation);
    IDCompositionVisual2_Release(visual);
    IDCompositionSurface_Release(surface);
    release_test_context(&context);

    /* A transform with a pending animation can outlive its device. */
    {
        IDCompositionDesktopDevice *device;
        IDCompositionRotateTransform *rotate;

        hr = pDCompositionCreateDevice3(NULL, &IID_IDCompositionDesktopDevice, (void **)&device);
        ok(hr == S_OK, "Got hr %#lx.\n", hr);
        hr = IDCompositionDesktopDevice_CreateRotateTransform(device, &rotate);
        ok(hr == S_OK, "Got hr %#lx.\n", hr);
        hr = IDCompositionDesktopDevice_CreateAnimation(device, &animation);
        ok(hr == S_OK, "Got hr %#lx.\n", hr);
        hr = IDCompositionAnimation_AddSinusoidal(animation, 0.0, 0.0f, 90.0f, 1.0f, 0.0f);
        ok(hr == S_OK, "Got hr %#lx.\n", hr);
        hr = IDCompositionRotateTransform_SetAngle_1(rotate, animation);
        ok(hr == S_OK, "Got hr %#lx.\n", hr);
        IDCompositionAnimation_Release(animation);
        IDCompositionDesktopDevice_Release(device);
        hr = IDCompositionRotateTransform_SetAngle(rotate, 10.0f);
        ok(hr == S_OK, "Got hr %#lx.\n", hr);
        IDCompositionRotateTransform_Release(rotate);
    }
}

static void test_filter_effects(void)
{
    static const D2D1_MATRIX_5X4_F swap_red_blue =
    {{{
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f,
        0.0f, 0.0f, 0.0f, 0.0f,
    }}};
    IDCompositionColorMatrixEffect *color_matrix;
    IDCompositionSaturationEffect *saturation;
    IDCompositionGaussianBlurEffect *blur;
    struct test_context context;
    IDCompositionSurface *surface;
    IDCompositionVisual2 *visual;
    IUnknown *unknown;
    HRESULT hr;

    if (!init_test_context(&context))
        return;

    surface = create_solid_surface(&context, 50, 50, red);
    visual = create_child_visual(&context, context.root);
    IDCompositionVisual2_SetContent(visual, (IUnknown *)surface);

    hr = IDCompositionDevice3_CreateColorMatrixEffect(context.device3, &color_matrix);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionColorMatrixEffect_QueryInterface(color_matrix, &IID_IDCompositionFilterEffect, (void **)&unknown);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    IUnknown_Release(unknown);
    hr = IDCompositionColorMatrixEffect_SetMatrix(color_matrix, &swap_red_blue);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionColorMatrixEffect_SetMatrixElement(color_matrix, 5, 0, 1.0f);
    ok(hr == E_INVALIDARG, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_SetEffect(visual, (IDCompositionEffect *)color_matrix);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    check_color(context.hwnd, 10, 10, RGB(0, 0, 0xff), 1);

    /* Effects chain through their inputs. */
    hr = IDCompositionDevice3_CreateSaturationEffect(context.device3, &saturation);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionSaturationEffect_SetSaturation(saturation, 0.0f);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionSaturationEffect_SetInput(saturation, 0, (IUnknown *)color_matrix, 0);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_SetEffect(visual, (IDCompositionEffect *)saturation);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    /* Blue at no saturation is its luminance, 0.072. */
    check_color(context.hwnd, 10, 10, RGB(0x12, 0x12, 0x12), 2);

    hr = IDCompositionDevice3_CreateGaussianBlurEffect(context.device3, &blur);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionGaussianBlurEffect_SetStandardDeviation(blur, 2.0f);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_SetEffect(visual, (IDCompositionEffect *)blur);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    /* The inside stays, the edge is softened. */
    check_color(context.hwnd, 25, 25, RGB(0xff, 0, 0), 1);
    ok(!compare_color(get_screen_color(context.hwnd, 50, 25), RGB(0xff, 0, 0), 8)
            && !compare_color(get_screen_color(context.hwnd, 50, 25), context.background, 8),
            "Expected a blurred edge.\n");

    IDCompositionGaussianBlurEffect_Release(blur);
    IDCompositionSaturationEffect_Release(saturation);
    IDCompositionColorMatrixEffect_Release(color_matrix);
    IDCompositionVisual2_Release(visual);
    IDCompositionSurface_Release(surface);
    release_test_context(&context);
}

static void test_surface_handle(void)
{
    DXGI_SWAP_CHAIN_DESC1 desc = {0};
    IDXGIFactoryMedia *media_factory;
    struct test_context context;
    IDXGISwapChain1 *swapchain;
    IDCompositionVisual2 *visual;
    IDXGIFactory2 *factory;
    IUnknown *surface;
    HANDLE handle;
    HRESULT hr;

    if (!pDCompositionCreateSurfaceHandle)
    {
        win_skip("DCompositionCreateSurfaceHandle() is not available.\n");
        return;
    }
    if (!init_test_context(&context))
        return;

    factory = get_factory(context.d3d11_device);
    hr = IDXGIFactory2_QueryInterface(factory, &IID_IDXGIFactoryMedia, (void **)&media_factory);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    IDXGIFactory2_Release(factory);
    if (FAILED(hr))
    {
        release_test_context(&context);
        return;
    }

    hr = pDCompositionCreateSurfaceHandle(COMPOSITIONOBJECT_ALL_ACCESS, NULL, NULL);
    ok(hr == E_INVALIDARG, "Got hr %#lx.\n", hr);
    hr = pDCompositionCreateSurfaceHandle(COMPOSITIONOBJECT_ALL_ACCESS, NULL, &handle);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    ok(handle && handle != INVALID_HANDLE_VALUE, "Got handle %p.\n", handle);

    hr = IDCompositionDesktopDevice_CreateSurfaceFromHandle(context.device, GetCurrentProcess(), &surface);
    ok(hr == E_HANDLE, "Got hr %#lx.\n", hr);

    /* Chromium asks for YUV first, then falls back to BGRA. */
    desc.Width = 64;
    desc.Height = 64;
    desc.Format = DXGI_FORMAT_NV12;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    desc.Flags = DXGI_SWAP_CHAIN_FLAG_YUV_VIDEO | DXGI_SWAP_CHAIN_FLAG_FULLSCREEN_VIDEO;
    hr = IDXGIFactoryMedia_CreateSwapChainForCompositionSurfaceHandle(media_factory,
            (IUnknown *)context.d3d11_device, handle, &desc, NULL, &swapchain);
    if (SUCCEEDED(hr))
        IDXGISwapChain1_Release(swapchain);
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.Flags = DXGI_SWAP_CHAIN_FLAG_FULLSCREEN_VIDEO;
    hr = IDXGIFactoryMedia_CreateSwapChainForCompositionSurfaceHandle(media_factory,
            (IUnknown *)context.d3d11_device, handle, &desc, NULL, &swapchain);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    if (FAILED(hr))
        goto done;

    fill_swapchain(context.d3d11_device, swapchain, green);
    hr = IDXGISwapChain1_Present(swapchain, 0, 0);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);

    /* Through a surface made from the handle... */
    hr = IDCompositionDesktopDevice_CreateSurfaceFromHandle(context.device, handle, &surface);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    visual = create_child_visual(&context, context.root);
    hr = IDCompositionVisual2_SetContent(visual, surface);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    check_color(context.hwnd, 10, 10, RGB(0, 0xff, 0), 0);

    /* ...which follows the presents. */
    fill_swapchain(context.d3d11_device, swapchain, blue);
    hr = IDXGISwapChain1_Present(swapchain, 0, 0);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    check_color(context.hwnd, 10, 10, RGB(0, 0, 0xff), 0);

    /* And as the swapchain itself, as Chromium does. */
    hr = IDCompositionVisual2_SetContent(visual, (IUnknown *)swapchain);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    hr = IDCompositionVisual2_SetOffsetX(visual, 100.0f);
    ok(hr == S_OK, "Got hr %#lx.\n", hr);
    commit(&context);
    check_color(context.hwnd, 110, 10, RGB(0, 0, 0xff), 0);

    IDCompositionVisual2_Release(visual);
    IUnknown_Release(surface);
    IDXGISwapChain1_Release(swapchain);
done:
    ok(CloseHandle(handle), "Failed to close the handle.\n");
    IDXGIFactoryMedia_Release(media_factory);
    release_test_context(&context);
}

static void test_commit_completion(void)
{
    LARGE_INTEGER start, end, frequency;
    struct test_context context;
    unsigned int i;
    HRESULT hr;
    float ms;

    if (!init_test_context(&context))
        return;

    QueryPerformanceFrequency(&frequency);

    /* Waiting for changes paces the caller to the frame rate. */
    QueryPerformanceCounter(&start);
    for (i = 0; i < 30; ++i)
    {
        hr = IDCompositionVisual2_SetOffsetX(context.root, (float)(i + 1));
        ok(hr == S_OK, "Got hr %#lx.\n", hr);
        hr = IDCompositionDesktopDevice_Commit(context.device);
        ok(hr == S_OK, "Got hr %#lx.\n", hr);
        hr = IDCompositionDesktopDevice_WaitForCommitCompletion(context.device);
        ok(hr == S_OK, "Got hr %#lx.\n", hr);
    }
    QueryPerformanceCounter(&end);
    ms = (end.QuadPart - start.QuadPart) * 1000.0f / frequency.QuadPart;
    ok(ms > 100.0f, "Got %.2f ms.\n", ms);

    /* There is nothing to wait for when the last commit is done. */
    ms = 0.0f;
    for (i = 0; i < 10; ++i)
    {
        Sleep(50);
        QueryPerformanceCounter(&start);
        hr = IDCompositionDesktopDevice_WaitForCommitCompletion(context.device);
        ok(hr == S_OK, "Got hr %#lx.\n", hr);
        QueryPerformanceCounter(&end);
        ms += (end.QuadPart - start.QuadPart) * 1000.0f / frequency.QuadPart;
    }
    ok(ms < 50.0f, "Got %.2f ms.\n", ms);

    release_test_context(&context);
}

START_TEST(dcomp)
{
    HMODULE module = LoadLibraryA("dcomp.dll");

    if (!module)
    {
        win_skip("dcomp.dll is not available.\n");
        return;
    }

    pDCompositionCreateDevice = (void *)GetProcAddress(module, "DCompositionCreateDevice");
    pDCompositionCreateDevice2 = (void *)GetProcAddress(module, "DCompositionCreateDevice2");
    pDCompositionCreateDevice3 = (void *)GetProcAddress(module, "DCompositionCreateDevice3");
    pDCompositionCreateSurfaceHandle = (void *)GetProcAddress(module, "DCompositionCreateSurfaceHandle");

    test_create_device();
    test_target();
    test_visual_tree();
    test_swapchain_content(FALSE);
    test_swapchain_content(TRUE);
    test_transparent_content();
    test_surface();
    test_transforms();
    test_clips();
    test_opacity();
    test_animation();
    test_filter_effects();
    test_surface_handle();
    test_commit_completion();
}
