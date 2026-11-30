#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#define INITGUID
#define WIDL_C_INLINE_WRAPPERS
#include <windows.h>
#include <d3d9.h>
#include <d3d9on12.h>
#include <d3d11.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <stdio.h>
#include <string.h>

typedef HRESULT (WINAPI *create_factory_fn)(REFIID, void **);
typedef IDirect3D9 *(WINAPI *create9_fn)(UINT);
typedef IDirect3D9 *(WINAPI *create9on12_fn)(UINT, D3D9ON12_ARGS *, UINT);

static FILE *result;
static const float clear_color[4] = {0.125f, 0.75f, 0.375f, 1.0f};
static COLORREF marker = RGB(144, 48, 176);

static int report_hr(const char *step, HRESULT hr)
{
    fprintf(result, "%s hr=%08lx\n", step, (unsigned long)(DWORD)hr);
    fflush(result);
    return SUCCEEDED(hr);
}

static HMODULE load(const char *name)
{
    HMODULE module = LoadLibraryExA(name, NULL, strchr(name, '\\') ? LOAD_WITH_ALTERED_SEARCH_PATH : 0);
    DWORD error = module ? 0 : GetLastError();
    char path[MAX_PATH] = "";
    if (module)
        GetModuleFileNameA(module, path, sizeof(path));
    fprintf(result, "load %s error=%lu mapped=%s\n", name, (unsigned long)error, path);
    fflush(result);
    return module;
}

static void report_module(const char *name)
{
    HMODULE module = GetModuleHandleA(name);
    char path[MAX_PATH] = "";
    if (module)
        GetModuleFileNameA(module, path, sizeof(path));
    fprintf(result, "module %s mapped=%s\n", name, path);
    fflush(result);
}

static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    PAINTSTRUCT paint;
    HBRUSH brush;
    switch (message)
    {
    case WM_PAINT:
        BeginPaint(hwnd, &paint);
        brush = CreateSolidBrush(marker);
        FillRect(paint.hdc, &paint.rcPaint, brush);
        DeleteObject(brush);
        EndPaint(hwnd, &paint);
        return 0;
    default:
        return DefWindowProcA(hwnd, message, wparam, lparam);
    }
}

static HWND open_window(void)
{
    WNDCLASSA cls = {0};
    HWND hwnd;
    cls.lpfnWndProc = window_proc;
    cls.hInstance = GetModuleHandleW(NULL);
    cls.lpszClassName = "HangoverWarpProbe";
    if (!RegisterClassA(&cls))
        return NULL;

    hwnd = CreateWindowA(cls.lpszClassName, "WARP probe", WS_OVERLAPPEDWINDOW,
            60, 80, 384, 280, NULL, NULL, cls.hInstance, NULL);
    if (hwnd)
    {
        ShowWindow(hwnd, SW_SHOW);
        UpdateWindow(hwnd);
    }
    fprintf(result, "window=%d\n", hwnd != NULL);
    fflush(result);
    return hwnd;
}

static void pump(void)
{
    MSG msg;
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
    {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}

static int module_probe(const char *name, BOOL imports_only)
{
    HMODULE module;
    const char *exports[] = {"OpenAdapter10_2", "OpenAdapter12", "OpenAdapter_Private",
        "GetPrivateDDITable", "D3D11CreateDevice", "D3D12CreateDevice", "OpenAdapter_D3D11On12"};
    unsigned int i;

    if (imports_only)
    {
        module = LoadLibraryExA(name, NULL, DONT_RESOLVE_DLL_REFERENCES);
        fprintf(result, "map_without_imports=%d win32=%lu\n", module != NULL,
                (unsigned long)(module ? 0 : GetLastError()));
        return module ? 0 : 1;
    }
    if (!(module = load(name)))
        return 1;
    for (i = 0; i < sizeof(exports) / sizeof(exports[0]); ++i)
        if (GetProcAddress(module, exports[i]))
            fprintf(result, "export %s\n", exports[i]);
    return 0;
}

static void report_adapter(IDXGIAdapter1 *adapter)
{
    DXGI_ADAPTER_DESC1 desc;
    if (report_hr("GetDesc1", IDXGIAdapter1_GetDesc1(adapter, &desc)))
        fprintf(result, "adapter=%ls vendor=%04x device=%04x flags=%x luid=%08lx:%08lx\n",
                desc.Description, desc.VendorId, desc.DeviceId, desc.Flags,
                (unsigned long)(DWORD)desc.AdapterLuid.HighPart, (unsigned long)desc.AdapterLuid.LowPart);
    fflush(result);
}

static ULONGLONG time_ticks(FILETIME value)
{
    return ((ULONGLONG)value.dwHighDateTime << 32) | value.dwLowDateTime;
}

struct measurement
{
    ULONGLONG wall, cpu;
};

static struct measurement sample(void)
{
    FILETIME creation, exit, kernel = {0}, user = {0};
    struct measurement value;
    value.wall = GetTickCount64();
    GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user);
    value.cpu = time_ticks(kernel) + time_ticks(user);
    return value;
}

static void report_frames(struct measurement start, unsigned int frames)
{
    struct measurement end = sample();
    fprintf(result, "present_count=%u elapsed_ms=%llu cpu_ms=%.2f\n", frames,
            end.wall - start.wall, (end.cpu - start.cpu) / 10000.0);
    fflush(result);
}

static int d3d11_probe(const char *dll, D3D_DRIVER_TYPE type)
{
    HMODULE module = load(dll);
    PFN_D3D11_CREATE_DEVICE_AND_SWAP_CHAIN create;
    IDXGISwapChain *swapchain;
    ID3D11Device *device;
    ID3D11DeviceContext *context;
    ID3D11Texture2D *buffer;
    ID3D11RenderTargetView *target;
    IDXGIDevice *dxgi;
    IDXGIAdapter *adapter;
    IDXGIAdapter1 *adapter1;
    D3D_FEATURE_LEVEL feature_level;
    DXGI_SWAP_CHAIN_DESC desc = {0};
    struct measurement start;
    unsigned int frames = 0;

    if (!module || !(create = (void *)GetProcAddress(module, "D3D11CreateDeviceAndSwapChain")))
        return 1;
    desc.OutputWindow = open_window();
    if (!desc.OutputWindow)
        return 1;
    desc.BufferDesc.Width = 320;
    desc.BufferDesc.Height = 240;
    desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 1;
    desc.Windowed = TRUE;
    if (!report_hr("D3D11CreateDeviceAndSwapChain", create(NULL, type, NULL, 0, NULL, 0,
            D3D11_SDK_VERSION, &desc, &swapchain, &device, &feature_level, &context)))
        return 1;
    fprintf(result, "feature_level=%x\n", feature_level);
    report_module("d3d10warp.dll");
    if (SUCCEEDED(ID3D11Device_QueryInterface(device, &IID_IDXGIDevice, (void **)&dxgi))
            && SUCCEEDED(IDXGIDevice_GetAdapter(dxgi, &adapter))
            && SUCCEEDED(IDXGIAdapter_QueryInterface(adapter, &IID_IDXGIAdapter1, (void **)&adapter1)))
        report_adapter(adapter1);
    if (!report_hr("GetBuffer", IDXGISwapChain_GetBuffer(swapchain, 0, &IID_ID3D11Texture2D, (void **)&buffer))
            || !report_hr("CreateRenderTargetView", ID3D11Device_CreateRenderTargetView(device,
                    (ID3D11Resource *)buffer, NULL, &target)))
        return 1;

    start = sample();
    do
    {
        pump();
        ID3D11DeviceContext_ClearRenderTargetView(context, target, clear_color);
        if (FAILED(IDXGISwapChain_Present(swapchain, 1, 0)))
            break;
        ++frames;
    } while (GetTickCount64() - start.wall < 5000);
    report_frames(start, frames);
    return !frames;
}

static int d3d12_probe(const char *dll, BOOL warp)
{
    HMODULE dxgi = load("dxgi.dll"), d3d12 = load(dll);
    create_factory_fn create_factory;
    PFN_D3D12_CREATE_DEVICE create_device;
    IDXGIFactory4 *factory;
    IDXGIAdapter1 *adapter;
    ID3D12Device *device;
    ID3D12CommandQueue *queue;
    IDXGISwapChain1 *swapchain;
    IDXGISwapChain3 *swapchain3;
    ID3D12DescriptorHeap *heap;
    ID3D12CommandAllocator *allocator;
    ID3D12GraphicsCommandList *list;
    ID3D12Fence *fence;
    ID3D12Resource *buffers[2];
    D3D12_CPU_DESCRIPTOR_HANDLE handles[2];
    D3D12_COMMAND_QUEUE_DESC queue_desc = {0};
    D3D12_DESCRIPTOR_HEAP_DESC heap_desc = {0};
    DXGI_SWAP_CHAIN_DESC1 desc = {0};
    D3D12_RESOURCE_BARRIER barrier = {0};
    HANDLE event;
    HWND hwnd;
    struct measurement start;
    unsigned int i, frames = 0;

    if (!dxgi || !d3d12)
        return 1;
    create_factory = (void *)GetProcAddress(dxgi, "CreateDXGIFactory1");
    create_device = (void *)GetProcAddress(d3d12, "D3D12CreateDevice");
    if (!create_factory || !create_device || !(hwnd = open_window()))
        return 1;
    if (!report_hr("CreateDXGIFactory1", create_factory(&IID_IDXGIFactory4, (void **)&factory))
            || !report_hr(warp ? "EnumWarpAdapter" : "EnumAdapters1", warp
                    ? IDXGIFactory4_EnumWarpAdapter(factory, &IID_IDXGIAdapter1, (void **)&adapter)
                    : IDXGIFactory4_EnumAdapters1(factory, 0, &adapter)))
        return 1;
    report_adapter(adapter);
    if (!report_hr("D3D12CreateDevice", create_device((IUnknown *)adapter, D3D_FEATURE_LEVEL_11_0,
            &IID_ID3D12Device, (void **)&device)))
        return 1;
    report_module("d3d12core.dll");
    report_module("d3d10warp.dll");
    if (!report_hr("CreateCommandQueue", ID3D12Device_CreateCommandQueue(device, &queue_desc,
            &IID_ID3D12CommandQueue, (void **)&queue)))
        return 1;
    desc.Width = 320;
    desc.Height = 240;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    if (!report_hr("CreateSwapChainForHwnd", IDXGIFactory4_CreateSwapChainForHwnd(factory,
                    (IUnknown *)queue, hwnd, &desc, NULL, NULL, &swapchain))
            || !report_hr("QuerySwapChain3", IDXGISwapChain1_QueryInterface(swapchain,
                    &IID_IDXGISwapChain3, (void **)&swapchain3)))
        return 1;
    heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    heap_desc.NumDescriptors = 2;
    if (!report_hr("CreateDescriptorHeap", ID3D12Device_CreateDescriptorHeap(device, &heap_desc,
                    &IID_ID3D12DescriptorHeap, (void **)&heap))
            || !report_hr("CreateCommandAllocator", ID3D12Device_CreateCommandAllocator(device,
                    D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&allocator))
            || !report_hr("CreateCommandList", ID3D12Device_CreateCommandList(device, 0,
                    D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, NULL, &IID_ID3D12GraphicsCommandList, (void **)&list))
            || !report_hr("CreateFence", ID3D12Device_CreateFence(device, 0, D3D12_FENCE_FLAG_NONE,
                    &IID_ID3D12Fence, (void **)&fence)))
        return 1;
    if (!report_hr("CloseInitialList", ID3D12GraphicsCommandList_Close(list)))
        return 1;
    event = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!event)
        return 1;
    handles[0] = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(heap);
    handles[1].ptr = handles[0].ptr + ID3D12Device_GetDescriptorHandleIncrementSize(device, heap_desc.Type);
    for (i = 0; i < 2; ++i)
    {
        if (!report_hr("GetBuffer", IDXGISwapChain3_GetBuffer(swapchain3, i,
                &IID_ID3D12Resource, (void **)&buffers[i])))
            return 1;
        ID3D12Device_CreateRenderTargetView(device, buffers[i], NULL, handles[i]);
    }
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;

    start = sample();
    do
    {
        HRESULT hr;
        i = IDXGISwapChain3_GetCurrentBackBufferIndex(swapchain3);
        pump();
        if (FAILED(hr = ID3D12CommandAllocator_Reset(allocator))
                || FAILED(hr = ID3D12GraphicsCommandList_Reset(list, allocator, NULL)))
            return !report_hr("Reset", hr);
        barrier.Transition.pResource = buffers[i];
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &barrier);
        ID3D12GraphicsCommandList_ClearRenderTargetView(list, handles[i], clear_color, 0, NULL);
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &barrier);
        if (FAILED(hr = ID3D12GraphicsCommandList_Close(list)))
            return !report_hr("Close", hr);
        ID3D12CommandQueue_ExecuteCommandLists(queue, 1, (ID3D12CommandList **)&list);
        if (FAILED(hr = IDXGISwapChain3_Present(swapchain3, 1, 0)))
            return !report_hr("Present", hr);
        if (FAILED(hr = ID3D12CommandQueue_Signal(queue, fence, frames + 1))
                || FAILED(hr = ID3D12Fence_SetEventOnCompletion(fence, frames + 1, event)))
            return !report_hr("Fence", hr);
        if (WaitForSingleObject(event, 2000) != WAIT_OBJECT_0)
            return !report_hr("FenceWait", HRESULT_FROM_WIN32(ERROR_TIMEOUT));
        ++frames;
    } while (GetTickCount64() - start.wall < 5000);
    report_frames(start, frames);
    return !frames;
}

static int d3d9_probe(const char *dll, BOOL on12)
{
    HMODULE module = load(dll);
    create9_fn create;
    create9on12_fn create_on12;
    D3D9ON12_ARGS args = {0};
    IDirect3D9 *d3d;
    IDirect3DDevice9 *device;
    IDirect3DDevice9On12 *interop;
    ID3D12Device *underlying;
    D3DADAPTER_IDENTIFIER9 adapter;
    D3DPRESENT_PARAMETERS desc = {0};
    struct measurement start;
    unsigned int frames = 0;

    if (!module)
        return 1;
    if (on12)
    {
        create_on12 = (void *)GetProcAddress(module, "Direct3DCreate9On12");
        if (!create_on12)
            return !report_hr("Direct3DCreate9On12-export", HRESULT_FROM_WIN32(GetLastError()));
        args.Enable9On12 = TRUE;
        d3d = create_on12(D3D_SDK_VERSION, &args, 1);
    }
    else
    {
        create = (void *)GetProcAddress(module, "Direct3DCreate9");
        if (!create)
            return 1;
        d3d = create(D3D_SDK_VERSION);
    }
    fprintf(result, "d3d9_created=%d\n", d3d != NULL);
    fflush(result);
    if (!d3d)
        return 1;
    if (SUCCEEDED(IDirect3D9_GetAdapterIdentifier(d3d, 0, 0, &adapter)))
        fprintf(result, "adapter=%s driver=%s vendor=%04lx device=%04lx\n", adapter.Description,
                adapter.Driver, (unsigned long)adapter.VendorId, (unsigned long)adapter.DeviceId);
    desc.hDeviceWindow = open_window();
    if (!desc.hDeviceWindow)
        return 1;
    desc.BackBufferWidth = 320;
    desc.BackBufferHeight = 240;
    desc.BackBufferFormat = D3DFMT_UNKNOWN;
    desc.BackBufferCount = 1;
    desc.SwapEffect = D3DSWAPEFFECT_DISCARD;
    desc.Windowed = TRUE;
    desc.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    if (!report_hr("CreateDevice", IDirect3D9_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, desc.hDeviceWindow,
            D3DCREATE_SOFTWARE_VERTEXPROCESSING, &desc, &device)))
        return 1;
    report_module("d3d9on12.dll");
    report_module("d3d12.dll");
    if (report_hr("QueryDevice9On12", IDirect3DDevice9_QueryInterface(device,
            &IID_IDirect3DDevice9On12, (void **)&interop)))
    {
        report_hr("GetD3D12Device", IDirect3DDevice9On12_GetD3D12Device(interop,
                &IID_ID3D12Device, (void **)&underlying));
        IDirect3DDevice9On12_Release(interop);
    }
    start = sample();
    do
    {
        HRESULT hr;
        pump();
        if (FAILED(hr = IDirect3DDevice9_Clear(device, 0, NULL, D3DCLEAR_TARGET,
                D3DCOLOR_XRGB(32, 192, 96), 1.0f, 0)))
            return !report_hr("Clear", hr);
        if (FAILED(hr = IDirect3DDevice9_Present(device, NULL, NULL, NULL, NULL)))
            return !report_hr("Present", hr);
        ++frames;
    } while (GetTickCount64() - start.wall < 5000);
    report_frames(start, frames);
    return !frames;
}

int main(int argc, char **argv)
{
    char path[MAX_PATH];
    int rc = 2;
    ULONGLONG until;
    if (argc < 4 || strspn(argv[1], "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_") != strlen(argv[1]))
        return 2;
    snprintf(path, sizeof(path), "C:\\warp-lab\\%s.txt", argv[1]);
    if (!(result = fopen(path, "wb")))
        return 2;
    setvbuf(result, NULL, _IONBF, 0);
    fprintf(result, "mode=%s bits=%u\n", argv[2], (unsigned int)(sizeof(void *) * 8));

    if (!strcmp(argv[2], "window"))
    {
        marker = RGB(32, 192, 96);
        rc = !open_window();
        until = GetTickCount64() + 5000;
        while (!rc && GetTickCount64() < until)
        {
            pump();
            Sleep(20);
        }
    }
    else if (!strcmp(argv[2], "load"))
        rc = module_probe(argv[3], FALSE);
    else if (!strcmp(argv[2], "map"))
        rc = module_probe(argv[3], TRUE);
    else if (!strcmp(argv[2], "d3d11-warp"))
        rc = d3d11_probe(argv[3], D3D_DRIVER_TYPE_WARP);
    else if (!strcmp(argv[2], "d3d11-hw"))
        rc = d3d11_probe(argv[3], D3D_DRIVER_TYPE_HARDWARE);
    else if (!strcmp(argv[2], "d3d12-warp"))
        rc = d3d12_probe(argv[3], TRUE);
    else if (!strcmp(argv[2], "d3d12-hw"))
        rc = d3d12_probe(argv[3], FALSE);
    else if (!strcmp(argv[2], "d3d9"))
        rc = d3d9_probe(argv[3], FALSE);
    else if (!strcmp(argv[2], "d3d9on12"))
        rc = d3d9_probe(argv[3], TRUE);
    fprintf(result, "done=%d\n", rc);
    fclose(result);
    return rc;
}
