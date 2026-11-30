/* D3D12 の裏方 (WARP)。1 枚分の命令を 1 つの命令リストに記録して、毎枚実行する。
 * 一部の Clear は ClearRenderTargetView・ClearDepthStencilView の矩形で行う。 */
#define COBJMACROS
#define CINTERFACE
#define WIDL_C_INLINE_WRAPPERS
#include "bench.h"
#include <initguid.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <string.h>

ID3DBlob *compile_hlsl(const char *src, const char *entry, const char *profile);
void warp_module_info(char *out, size_t size);
void adapter_info(IDXGIAdapter1 *a, char *out, size_t size);
extern const char hlsl_quad[];

static ID3D12Device *dev;
static ID3D12CommandQueue *queue;
static ID3D12CommandAllocator *alloc_frame, *alloc_util;
static ID3D12GraphicsCommandList *frame_list, *util_list;
static ID3D12Fence *fence;
static UINT64 fence_value;
static HANDLE fence_event;
static ID3D12RootSignature *root;
static ID3D12PipelineState *pso[ST_COUNT];
static ID3D12Resource *tex[MAX_TARGETS], *depth_tex, *sprite, *upload;
static ID3D12DescriptorHeap *rtv_heap, *dsv_heap, *srv_heap;
static UINT rtv_step, srv_step;
static D3D12_RESOURCE_STATES state[MAX_TARGETS];

#define HR(call) do { HRESULT hr_ = (call); if (FAILED(hr_)) fail("%s = %#lx", #call, hr_); } while (0)

static D3D12_CPU_DESCRIPTOR_HANDLE rtv(int i)
{
    D3D12_CPU_DESCRIPTOR_HANDLE h = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(rtv_heap);
    h.ptr += (SIZE_T)i * rtv_step;
    return h;
}

static D3D12_CPU_DESCRIPTOR_HANDLE dsv(void)
{
    return ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(dsv_heap);
}

static D3D12_GPU_DESCRIPTOR_HANDLE srv_gpu(int i)
{
    D3D12_GPU_DESCRIPTOR_HANDLE h = ID3D12DescriptorHeap_GetGPUDescriptorHandleForHeapStart(srv_heap);
    h.ptr += (UINT64)i * srv_step;
    return h;
}

static void transition(ID3D12GraphicsCommandList *l, int t, D3D12_RESOURCE_STATES to)
{
    if (state[t] == to) return;
    D3D12_RESOURCE_BARRIER b = {0};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = tex[t];
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = state[t];
    b.Transition.StateAfter = to;
    ID3D12GraphicsCommandList_ResourceBarrier(l, 1, &b);
    state[t] = to;
}

static void wait_gpu(void)
{
    HR(ID3D12CommandQueue_Signal(queue, fence, ++fence_value));
    if (ID3D12Fence_GetCompletedValue(fence) < fence_value) {
        HR(ID3D12Fence_SetEventOnCompletion(fence, fence_value, fence_event));
        WaitForSingleObject(fence_event, INFINITE);
    }
}

static void execute(ID3D12GraphicsCommandList *l)
{
    ID3D12CommandList *lists[] = {(ID3D12CommandList *)l};
    ID3D12CommandQueue_ExecuteCommandLists(queue, 1, lists);
}

static ID3D12Resource *committed(D3D12_HEAP_TYPE heap, const D3D12_RESOURCE_DESC *d, D3D12_RESOURCE_STATES s,
                                 const D3D12_CLEAR_VALUE *cv)
{
    D3D12_HEAP_PROPERTIES hp = {heap};
    ID3D12Resource *r;
    HR(ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, d, s, cv, &IID_ID3D12Resource, (void **)&r));
    return r;
}

static D3D12_RESOURCE_DESC tex_desc(int w, int h, DXGI_FORMAT f, D3D12_RESOURCE_FLAGS flags)
{
    D3D12_RESOURCE_DESC d = {0};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = w;
    d.Height = h;
    d.DepthOrArraySize = d.MipLevels = 1;
    d.Format = f;
    d.SampleDesc.Count = 1;
    d.Flags = flags;
    return d;
}

static D3D12_RESOURCE_DESC buf_desc(UINT64 size)
{
    D3D12_RESOURCE_DESC d = {0};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = size;
    d.Height = d.DepthOrArraySize = d.MipLevels = 1;
    d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return d;
}

static void record(ID3D12GraphicsCommandList *l)
{
    int t = -1, bound = -1;
    ID3D12DescriptorHeap *heaps[] = {srv_heap};
    ID3D12GraphicsCommandList_SetDescriptorHeaps(l, 1, heaps);
    ID3D12GraphicsCommandList_SetGraphicsRootSignature(l, root);
    ID3D12GraphicsCommandList_IASetPrimitiveTopology(l, D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    for (int i = 0; i < wl.nops; i++) {
        const struct op *o = &wl.ops[i];
        if (o->kind == OP_BEGIN) {
            t = o->target;
            transition(l, t, D3D12_RESOURCE_STATE_RENDER_TARGET);
            D3D12_CPU_DESCRIPTOR_HANDLE r = rtv(t), d = dsv();
            ID3D12GraphicsCommandList_OMSetRenderTargets(l, 1, &r, FALSE, wl.targets[t].depth ? &d : NULL);
            D3D12_RECT sc = {0, 0, wl.targets[t].w, wl.targets[t].h};
            ID3D12GraphicsCommandList_RSSetScissorRects(l, 1, &sc);
        } else if (o->kind == OP_VIEWPORT) {
            D3D12_VIEWPORT v = {(float)o->rect[0], (float)o->rect[1], (float)o->rect[2], (float)o->rect[3], 0, 1};
            ID3D12GraphicsCommandList_RSSetViewports(l, 1, &v);
        } else if (o->kind == OP_CLEAR) {
            D3D12_RECT r = {o->rect[0], o->rect[1], o->rect[0] + o->rect[2], o->rect[1] + o->rect[3]};
            UINT n = o->rect[2] ? 1 : 0;
            if (o->clear_color) ID3D12GraphicsCommandList_ClearRenderTargetView(l, rtv(t), o->color, n, n ? &r : NULL);
            if (o->clear_depth)
                ID3D12GraphicsCommandList_ClearDepthStencilView(l, dsv(), D3D12_CLEAR_FLAG_DEPTH, 1, 0, n, n ? &r : NULL);
        } else if (o->kind == OP_DRAW) {
            if (o->src) {
                /* 元の描き先は今の描き先と違う (gles-frame の順に自己参照は無い)。 */
                int s = o->src - 1;
                if (state[s] != D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE) {
                    transition(l, s, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                }
            }
            if (bound != o->state) {
                ID3D12GraphicsCommandList_SetPipelineState(l, pso[o->state]);
                bound = o->state;
            }
            float c[12] = {o->pos[0], o->pos[1], o->pos[2], o->pos[3], o->tint[0], o->tint[1], o->tint[2],
                           o->tint[3], o->uvoff[0], o->uvoff[1], (float)o->flip, 0};
            ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstants(l, 0, 12, c, 0);
            ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(l, 1, srv_gpu(o->src));
            ID3D12GraphicsCommandList_DrawInstanced(l, 4, 1, 0, 0);
        }
    }
    for (int i = 0; i < wl.ntargets; i++) transition(l, i, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
}

static ID3D12PipelineState *make_pso(int s, ID3DBlob *vs, ID3DBlob *ps)
{
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d;
    memset(&d, 0, sizeof(d));
    d.pRootSignature = root;
    d.VS.pShaderBytecode = ID3D10Blob_GetBufferPointer(vs);
    d.VS.BytecodeLength = ID3D10Blob_GetBufferSize(vs);
    d.PS.pShaderBytecode = ID3D10Blob_GetBufferPointer(ps);
    d.PS.BytecodeLength = ID3D10Blob_GetBufferSize(ps);
    D3D12_RENDER_TARGET_BLEND_DESC *rt = &d.BlendState.RenderTarget[0];
    rt->RenderTargetWriteMask = 0xf;
    rt->LogicOp = D3D12_LOGIC_OP_NOOP;
    rt->SrcBlend = rt->SrcBlendAlpha = D3D12_BLEND_ONE;
    rt->DestBlend = rt->DestBlendAlpha = D3D12_BLEND_ZERO;
    rt->BlendOp = rt->BlendOpAlpha = D3D12_BLEND_OP_ADD;
    if (s == ST_DEPTH_TEST_BLEND) {
        rt->BlendEnable = TRUE;
        rt->SrcBlend = rt->SrcBlendAlpha = D3D12_BLEND_SRC_ALPHA;
        rt->DestBlend = rt->DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    }
    d.SampleMask = 0xffffffff;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    d.RasterizerState.DepthClipEnable = TRUE;
    d.DepthStencilState.DepthEnable = s != ST_NODEPTH;
    d.DepthStencilState.DepthWriteMask = s == ST_DEPTH_WRITE ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
    d.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    d.NumRenderTargets = 1;
    d.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.DSVFormat = s == ST_NODEPTH ? DXGI_FORMAT_UNKNOWN : DXGI_FORMAT_D16_UNORM;
    d.SampleDesc.Count = 1;
    ID3D12PipelineState *p;
    HR(ID3D12Device_CreateGraphicsPipelineState(dev, &d, &IID_ID3D12PipelineState, (void **)&p));
    return p;
}

static int d3d12_init(const char *dll, struct result *r)
{
    IDXGIFactory4 *factory;
    IDXGIAdapter1 *adapter;
    HR(CreateDXGIFactory2(0, &IID_IDXGIFactory4, (void **)&factory));
    if (!strcmp(dll, "hw")) HR(IDXGIFactory4_EnumAdapters1(factory, 0, &adapter));
    else HR(IDXGIFactory4_EnumWarpAdapter(factory, &IID_IDXGIAdapter1, (void **)&adapter));
    adapter_info(adapter, r->driver, sizeof(r->driver));
    HR(D3D12CreateDevice((IUnknown *)adapter, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev));
    char warp[160];
    warp_module_info(warp, sizeof(warp));
    snprintf(r->note, sizeof(r->note), "%s", warp);

    D3D12_COMMAND_QUEUE_DESC qd = {D3D12_COMMAND_LIST_TYPE_DIRECT};
    HR(ID3D12Device_CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void **)&queue));
    HR(ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&alloc_frame));
    HR(ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&alloc_util));
    HR(ID3D12Device_CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence));
    fence_event = CreateEventA(NULL, FALSE, FALSE, NULL);

    D3D12_DESCRIPTOR_RANGE range = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
    D3D12_ROOT_PARAMETER params[2];
    memset(params, 0, sizeof(params));
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[0].Constants.Num32BitValues = 12;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 1;
    params[1].DescriptorTable.pDescriptorRanges = &range;
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC smp;
    memset(&smp, 0, sizeof(smp));
    smp.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    smp.AddressU = smp.AddressV = smp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    smp.MaxLOD = D3D12_FLOAT32_MAX;
    smp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC rd = {2, params, 1, &smp, D3D12_ROOT_SIGNATURE_FLAG_NONE};
    ID3DBlob *blob, *err;
    HR(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err));
    HR(ID3D12Device_CreateRootSignature(dev, 0, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob),
                                        &IID_ID3D12RootSignature, (void **)&root));
    ID3DBlob *vs = compile_hlsl(hlsl_quad, "vs", "vs_5_0"), *ps = compile_hlsl(hlsl_quad, "ps", "ps_5_0");
    for (int s = 0; s < ST_COUNT; s++) pso[s] = make_pso(s, vs, ps);

    D3D12_DESCRIPTOR_HEAP_DESC hd = {D3D12_DESCRIPTOR_HEAP_TYPE_RTV, MAX_TARGETS, 0, 0};
    HR(ID3D12Device_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&rtv_heap));
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    hd.NumDescriptors = 1;
    HR(ID3D12Device_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&dsv_heap));
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    hd.NumDescriptors = 1 + MAX_TARGETS;
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    HR(ID3D12Device_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&srv_heap));
    rtv_step = ID3D12Device_GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    srv_step = ID3D12Device_GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    D3D12_CPU_DESCRIPTOR_HANDLE srv_cpu = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(srv_heap);

    D3D12_RESOURCE_DESC d = tex_desc(TEX, TEX, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_NONE);
    sprite = committed(D3D12_HEAP_TYPE_DEFAULT, &d, D3D12_RESOURCE_STATE_COPY_DEST, NULL);
    ID3D12Device_CreateShaderResourceView(dev, sprite, NULL, srv_cpu);
    int need_depth = 0;
    for (int i = 0; i < wl.ntargets; i++) {
        d = tex_desc(wl.targets[i].w, wl.targets[i].h, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        D3D12_CLEAR_VALUE cv = {DXGI_FORMAT_R8G8B8A8_UNORM};
        tex[i] = committed(D3D12_HEAP_TYPE_DEFAULT, &d, D3D12_RESOURCE_STATE_RENDER_TARGET, &cv);
        state[i] = D3D12_RESOURCE_STATE_RENDER_TARGET;
        ID3D12Device_CreateRenderTargetView(dev, tex[i], NULL, rtv(i));
        D3D12_CPU_DESCRIPTOR_HANDLE h = srv_cpu;
        h.ptr += (SIZE_T)(1 + i) * srv_step;
        ID3D12Device_CreateShaderResourceView(dev, tex[i], NULL, h);
        need_depth |= wl.targets[i].depth;
    }
    if (need_depth) {
        d = tex_desc(W, H, DXGI_FORMAT_D16_UNORM, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
        D3D12_CLEAR_VALUE cv = {DXGI_FORMAT_D16_UNORM};
        cv.DepthStencil.Depth = 1;
        depth_tex = committed(D3D12_HEAP_TYPE_DEFAULT, &d, D3D12_RESOURCE_STATE_DEPTH_WRITE, &cv);
        ID3D12Device_CreateDepthStencilView(dev, depth_tex, NULL, dsv());
    }
    D3D12_RESOURCE_DESC bd = buf_desc(TEX * TEX * 4);
    upload = committed(D3D12_HEAP_TYPE_UPLOAD, &bd, D3D12_RESOURCE_STATE_GENERIC_READ, NULL);
    void *map;
    HR(ID3D12Resource_Map(upload, 0, NULL, &map));
    memcpy(map, sprite_pixels, TEX * TEX * 4);
    ID3D12Resource_Unmap(upload, 0, NULL);

    HR(ID3D12Device_CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc_util, NULL,
                                      &IID_ID3D12GraphicsCommandList, (void **)&util_list));
    D3D12_TEXTURE_COPY_LOCATION dst = {sprite, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX}, src = {upload, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};
    dst.SubresourceIndex = 0;
    src.PlacedFootprint.Footprint = (D3D12_SUBRESOURCE_FOOTPRINT){DXGI_FORMAT_R8G8B8A8_UNORM, TEX, TEX, 1, TEX * 4};
    ID3D12GraphicsCommandList_CopyTextureRegion(util_list, &dst, 0, 0, 0, &src, NULL);
    D3D12_RESOURCE_BARRIER b = {0};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = sprite;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    b.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    ID3D12GraphicsCommandList_ResourceBarrier(util_list, 1, &b);
    for (int i = 0; i < wl.ninit; i++) {
        const struct op *o = &wl.init[i];
        ID3D12GraphicsCommandList_ClearRenderTargetView(util_list, rtv(o->target), o->color, 0, NULL);
        if (o->clear_depth) ID3D12GraphicsCommandList_ClearDepthStencilView(util_list, dsv(), D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, NULL);
    }
    for (int i = 0; i < wl.ntargets; i++) transition(util_list, i, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    HR(ID3D12GraphicsCommandList_Close(util_list));
    execute(util_list);
    wait_gpu();

    HR(ID3D12Device_CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc_frame, NULL,
                                      &IID_ID3D12GraphicsCommandList, (void **)&frame_list));
    record(frame_list);
    HR(ID3D12GraphicsCommandList_Close(frame_list));
    return 1;
}

static void d3d12_frame(void)
{
    execute(frame_list);
}

static void d3d12_finish(void)
{
    wait_gpu();
}

static int d3d12_readback(uint8_t *rgba)
{
    const struct target_desc *t = &wl.targets[wl.readback];
    UINT pitch = (t->w * 4 + 255) & ~255u;
    D3D12_RESOURCE_DESC bd = buf_desc((UINT64)pitch * t->h);
    ID3D12Resource *rb = committed(D3D12_HEAP_TYPE_READBACK, &bd, D3D12_RESOURCE_STATE_COPY_DEST, NULL);
    HR(ID3D12CommandAllocator_Reset(alloc_util));
    HR(ID3D12GraphicsCommandList_Reset(util_list, alloc_util, NULL));
    transition(util_list, wl.readback, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION src = {tex[wl.readback], D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX},
                                dst = {rb, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};
    src.SubresourceIndex = 0;
    dst.PlacedFootprint.Footprint = (D3D12_SUBRESOURCE_FOOTPRINT){DXGI_FORMAT_R8G8B8A8_UNORM, (UINT)t->w, (UINT)t->h, 1, pitch};
    ID3D12GraphicsCommandList_CopyTextureRegion(util_list, &dst, 0, 0, 0, &src, NULL);
    transition(util_list, wl.readback, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    HR(ID3D12GraphicsCommandList_Close(util_list));
    execute(util_list);
    wait_gpu();
    void *map;
    HR(ID3D12Resource_Map(rb, 0, NULL, &map));
    for (int y = 0; y < t->h; y++) memcpy(rgba + (size_t)y * t->w * 4, (uint8_t *)map + (size_t)y * pitch, t->w * 4);
    ID3D12Resource_Unmap(rb, 0, NULL);
    return 1;
}

static void d3d12_shutdown(void) {}

const struct backend backend_d3d12 = {"d3d12", d3d12_init, d3d12_frame, d3d12_finish, d3d12_readback, d3d12_shutdown};
