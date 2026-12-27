/* SPDX-License-Identifier: MIT */
#include <d3d10_1.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

template <typename T> struct com
{
    T *ptr = nullptr;
    ~com() { if (ptr) ptr->Release(); }
    T *operator->() const { return ptr; }
};

static void check(HRESULT hr, const char *operation)
{
    if (FAILED(hr))
    {
        std::fprintf(stderr, "%s: %#lx\n", operation, static_cast<unsigned long>(hr));
        std::exit(2);
    }
}
#define CHECK(operation) check((operation), #operation)

static void compile(const char *entry, const char *profile, ID3DBlob **code, const char *layer = "0")
{
    static const char source[] =
        "float4 vs(uint id : SV_VertexID) : SV_Position {"
        " return float4(id == 1 ? 3 : -1, id == 2 ? 3 : -1, 0.25, 1); }"
        "struct LayerVertex { float4 pos : SV_Position; uint layer : SV_RenderTargetArrayIndex; };"
        "[maxvertexcount(3)]"
        "void gs(triangle float4 p[3] : SV_Position, inout TriangleStream<LayerVertex> outStream) {"
        " for (int i = 0; i < 3; ++i) {"
        "   LayerVertex v; v.pos = p[i]; v.layer = TARGET_LAYER; outStream.Append(v);"
        " } }"
        "float4 near_ps() : SV_Target { return float4(1, 0, 0, 1); }"
        "float4 far_ps(out float depth : SV_Depth) : SV_Target {"
        " depth = 0.75; return float4(0, 1, 0, 1); }";
    const D3D_SHADER_MACRO macros[] = {{"TARGET_LAYER", layer}, {nullptr, nullptr}};
    CHECK(D3DCompile(source, sizeof(source) - 1, nullptr, macros, nullptr,
            entry, profile, 0, 0, code, nullptr));
}

struct d3d10
{
    static constexpr bool v11 = false;
    using texture = ID3D10Texture2D;
    using texture_desc = D3D10_TEXTURE2D_DESC;
    using rtv = ID3D10RenderTargetView;
    using dsv = ID3D10DepthStencilView;
    using raster = ID3D10RasterizerState;
    using raster_desc = D3D10_RASTERIZER_DESC;
    using depth_state = ID3D10DepthStencilState;
    using depth_desc = D3D10_DEPTH_STENCIL_DESC;
    using viewport = D3D10_VIEWPORT;
    using vs = ID3D10VertexShader;
    using gs = ID3D10GeometryShader;
    using ps = ID3D10PixelShader;
    using dsv_desc = D3D10_DEPTH_STENCIL_VIEW_DESC;
};

struct d3d11
{
    static constexpr bool v11 = true;
    using texture = ID3D11Texture2D;
    using texture_desc = D3D11_TEXTURE2D_DESC;
    using rtv = ID3D11RenderTargetView;
    using dsv = ID3D11DepthStencilView;
    using raster = ID3D11RasterizerState;
    using raster_desc = D3D11_RASTERIZER_DESC;
    using depth_state = ID3D11DepthStencilState;
    using depth_desc = D3D11_DEPTH_STENCIL_DESC;
    using viewport = D3D11_VIEWPORT;
    using vs = ID3D11VertexShader;
    using gs = ID3D11GeometryShader;
    using ps = ID3D11PixelShader;
    using dsv_desc = D3D11_DEPTH_STENCIL_VIEW_DESC;
};

static constexpr UINT width = 80, height = 45;
static const struct test_case
{
    const char *name;
    UINT dw, dh, color_layers, depth_layers, color_samples, depth_samples;
    UINT view_layers = 0;
    UINT target_layer = 0;
    UINT depth_quality = 0;
    float initial_depth = 1;
    UINT clear_depth_layer = 0;
} cases[] = {
    {"equal", width, height, 1, 1, 1, 1},
    {"narrow", 64, height, 1, 1, 1, 1},
    {"short", width, 32, 1, 1, 1, 1},
    {"small", 64, 32, 1, 1, 1, 1},
    {"bioshock", 64, 48, 1, 1, 1, 1},
    {"large", 96, 48, 1, 1, 1, 1},
    {"layers-equal", width, height, 2, 2, 1, 1},
    {"layers-less", width, height, 2, 1, 1, 1},
    {"layers-more", width, height, 2, 3, 1, 1},
    {"layers-view-equal", width, height, 2, 3, 1, 1, 2},
    {"layers-view-less", width, height, 2, 3, 1, 1, 1},
    {"layers-write-equal", width, height, 2, 2, 1, 1, 0, 1},
    {"layers-write-less", width, height, 2, 1, 1, 1, 0, 1},
    {"layers-write-view-less", width, height, 2, 3, 1, 1, 1, 1},
    {"layers-fallback-one-zero", width, height, 2, 3, 1, 1, 1, 1, 0, 0},
    {"layers-fallback-one-full", width, height, 2, 3, 1, 1, 1, 1, 0, 1},
    {"layers-fallback-two-out-2", width, height, 4, 4, 1, 1, 2, 2, 0, 0, 1},
    {"layers-fallback-two-out-3", width, height, 4, 4, 1, 1, 2, 3, 0, 0, 1},
    {"layers-fallback-two-out-full", width, height, 4, 4, 1, 1, 2, 3, 0, 1, 1},
    {"layers-fallback-two-in-range", width, height, 4, 4, 1, 1, 2, 1, 0, 0, 1},
    {"layers-narrow", 64, height, 2, 2, 1, 1},
    {"msaa-equal", width, height, 1, 1, 4, 4},
    {"msaa-narrow", 64, height, 1, 1, 4, 4},
    {"msaa-depth", width, height, 1, 1, 1, 4},
    {"msaa-color", width, height, 1, 1, 4, 1},
    {"msaa-depth-small", 64, 32, 1, 1, 1, 4},
    {"msaa-color-small", 64, 32, 1, 1, 4, 1},
    {"msaa-quality", width, height, 1, 1, 4, 4, 0, 0, 1},
};

static void count_pixels(const void *data, UINT pitch, unsigned (&counts)[4])
{
    for (UINT y = 0; y < height; ++y)
        for (UINT x = 0; x < width; ++x)
        {
            const auto *p = static_cast<const unsigned char *>(data) + y * pitch + 4 * x;
            if (p[0] == 255 && !p[1] && !p[2] && p[3] == 255) ++counts[0];
            else if (!p[0] && p[1] == 255 && !p[2] && p[3] == 255) ++counts[1];
            else if (!p[0] && !p[1] && !p[2] && p[3] == 255) ++counts[2];
            else ++counts[3];
        }
}

template <typename Api, typename Device, typename Context>
static void run(Device *dev, Context *ctx, const char *api, const char *filter)
{
    com<ID3DBlob> code;
    com<typename Api::vs> vs;
    com<typename Api::gs> layer_shader[3];
    com<typename Api::ps> near_ps, far_ps;
    com<typename Api::raster> rs;

    compile("vs", "vs_4_0", &code.ptr);
    if constexpr (Api::v11)
        CHECK(dev->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &vs.ptr));
    else
        CHECK(dev->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), &vs.ptr));

    for (UINT i = 0; i < 3; ++i)
    {
        com<ID3DBlob> gs_code;
        const char layer[] = {static_cast<char>('1' + i), '\0'};
        compile("gs", "gs_4_0", &gs_code.ptr, layer);
        if constexpr (Api::v11)
            CHECK(dev->CreateGeometryShader(gs_code->GetBufferPointer(), gs_code->GetBufferSize(), nullptr, &layer_shader[i].ptr));
        else
            CHECK(dev->CreateGeometryShader(gs_code->GetBufferPointer(), gs_code->GetBufferSize(), &layer_shader[i].ptr));
    }

    const auto pixel_shader = [dev](const char *entry, typename Api::ps **shader)
    {
        com<ID3DBlob> blob;
        compile(entry, "ps_4_0", &blob.ptr);
        if constexpr (Api::v11)
            CHECK(dev->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, shader));
        else
            CHECK(dev->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), shader));
    };
    pixel_shader("near_ps", &near_ps.ptr);
    pixel_shader("far_ps", &far_ps.ptr);

    typename Api::raster_desc rd = {};
    rd.FillMode = static_cast<decltype(rd.FillMode)>(D3D11_FILL_SOLID);
    rd.CullMode = static_cast<decltype(rd.CullMode)>(D3D11_CULL_NONE);
    rd.DepthClipEnable = TRUE;
    rd.MultisampleEnable = TRUE;
    CHECK(dev->CreateRasterizerState(&rd, &rs.ptr));

    for (const auto &t : cases)
    {
        if (filter && std::strcmp(t.name, filter)) continue;
        const auto make_texture = [dev](UINT w, UINT h, UINT layers, UINT samples, UINT quality,
                DXGI_FORMAT format, UINT bind, bool staging, typename Api::texture **texture)
        {
            typename Api::texture_desc desc = {};
            desc.Width = w;
            desc.Height = h;
            desc.MipLevels = 1;
            desc.ArraySize = layers;
            desc.Format = format;
            desc.SampleDesc.Count = samples;
            desc.SampleDesc.Quality = quality;
            desc.BindFlags = bind;
            desc.Usage = static_cast<decltype(desc.Usage)>(staging ? D3D11_USAGE_STAGING : D3D11_USAGE_DEFAULT);
            desc.CPUAccessFlags = staging ? D3D11_CPU_ACCESS_READ : 0;
            CHECK(dev->CreateTexture2D(&desc, nullptr, texture));
        };
        constexpr auto rgba = DXGI_FORMAT_R8G8B8A8_UNORM;
        constexpr auto d24s8 = DXGI_FORMAT_D24_UNORM_S8_UINT;
        UINT cq = 0, dq = 0;
        CHECK(dev->CheckMultisampleQualityLevels(rgba, t.color_samples, &cq));
        CHECK(dev->CheckMultisampleQualityLevels(d24s8, t.depth_samples, &dq));
        if (!cq || t.depth_quality >= dq)
        {
            std::printf("%s %s unsupported-msaa\n", api, t.name);
            continue;
        }

        com<typename Api::texture> color, depth, old_color, resolve, readback;
        com<typename Api::rtv> rtv, old_rtv;
        com<typename Api::dsv> dsv;
        make_texture(width, height, t.color_layers, t.color_samples, 0, rgba,
                D3D11_BIND_RENDER_TARGET, false, &color.ptr);
        make_texture(t.dw, t.dh, t.depth_layers, t.depth_samples, t.depth_quality, d24s8,
                D3D11_BIND_DEPTH_STENCIL, false, &depth.ptr);
        make_texture(width, height, 1, 1, 0, rgba, D3D11_BIND_RENDER_TARGET, false, &old_color.ptr);
        make_texture(width, height, t.color_layers, 1, 0, rgba, 0, true, &readback.ptr);
        if (t.color_samples > 1)
            make_texture(width, height, t.color_layers, 1, 0, rgba, 0, false, &resolve.ptr);

        CHECK(dev->CreateRenderTargetView(color.ptr, nullptr, &rtv.ptr));
        CHECK(dev->CreateRenderTargetView(old_color.ptr, nullptr, &old_rtv.ptr));
        typename Api::dsv_desc dd = {};
        dd.Format = d24s8;
        dd.ViewDimension = static_cast<decltype(dd.ViewDimension)>(
                Api::v11 ? static_cast<unsigned>(D3D11_DSV_DIMENSION_TEXTURE2DARRAY)
                         : static_cast<unsigned>(D3D10_DSV_DIMENSION_TEXTURE2DARRAY));
        dd.Texture2DArray.FirstArraySlice = 1;
        dd.Texture2DArray.ArraySize = t.view_layers;
        CHECK(dev->CreateDepthStencilView(depth.ptr, t.view_layers ? &dd : nullptr, &dsv.ptr));

        for (const bool depth_on : {true, false})
        {
            typename Api::depth_desc ds = {};
            ds.DepthEnable = depth_on;
            ds.DepthWriteMask = static_cast<decltype(ds.DepthWriteMask)>(D3D11_DEPTH_WRITE_MASK_ALL);
            ds.DepthFunc = static_cast<decltype(ds.DepthFunc)>(D3D11_COMPARISON_LESS);
            ds.FrontFace.StencilFunc = ds.BackFace.StencilFunc =
                    static_cast<decltype(ds.FrontFace.StencilFunc)>(D3D11_COMPARISON_ALWAYS);
            ds.FrontFace.StencilFailOp = ds.BackFace.StencilFailOp =
                    static_cast<decltype(ds.FrontFace.StencilFailOp)>(D3D11_STENCIL_OP_KEEP);
            ds.FrontFace.StencilDepthFailOp = ds.BackFace.StencilDepthFailOp = ds.FrontFace.StencilFailOp;
            ds.FrontFace.StencilPassOp = ds.BackFace.StencilPassOp = ds.FrontFace.StencilFailOp;

            com<typename Api::depth_state> state;
            CHECK(dev->CreateDepthStencilState(&ds, &state.ptr));

            const float black[4] = {0, 0, 0, 1}, blue[4] = {0, 0, 1, 1};
            ctx->ClearRenderTargetView(rtv.ptr, black);
            ctx->ClearRenderTargetView(old_rtv.ptr, blue);
            constexpr UINT clear_depth = D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL;
            if (t.view_layers)
            {
                com<typename Api::dsv> whole_dsv;
                CHECK(dev->CreateDepthStencilView(depth.ptr, nullptr, &whole_dsv.ptr));
                ctx->ClearDepthStencilView(whole_dsv.ptr, clear_depth, 1 - t.initial_depth, 0);
            }
            ctx->ClearDepthStencilView(dsv.ptr, clear_depth, t.initial_depth, 0);
            if (t.clear_depth_layer)
            {
                com<typename Api::dsv> slice;
                auto slice_desc = dd;
                slice_desc.Texture2DArray.FirstArraySlice += t.clear_depth_layer;
                slice_desc.Texture2DArray.ArraySize = 1;
                CHECK(dev->CreateDepthStencilView(depth.ptr, &slice_desc, &slice.ptr));
                ctx->ClearDepthStencilView(slice.ptr, clear_depth, 1 - t.initial_depth, 0);
            }
            ctx->OMSetRenderTargets(1, &old_rtv.ptr, nullptr);
            ctx->OMSetRenderTargets(1, &rtv.ptr, dsv.ptr);
            com<typename Api::rtv> out_rtv;
            com<typename Api::dsv> out_dsv;
            ctx->OMGetRenderTargets(1, &out_rtv.ptr, &out_dsv.ptr);
            const char *bound = out_rtv.ptr == rtv.ptr ? "new" :
                    out_rtv.ptr == old_rtv.ptr ? "old" : out_rtv.ptr ? "other" : "null";

            ctx->OMSetDepthStencilState(state.ptr, 0);
            ctx->RSSetState(rs.ptr);
            const typename Api::viewport vp = {0, 0, width, height, 0, 1};
            ctx->RSSetViewports(1, &vp);
            ctx->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            auto *gs = t.target_layer ? layer_shader[t.target_layer - 1].ptr : nullptr;
            if constexpr (Api::v11)
            {
                ctx->VSSetShader(vs.ptr, nullptr, 0);
                ctx->GSSetShader(gs, nullptr, 0);
                ctx->PSSetShader(near_ps.ptr, nullptr, 0);
                ctx->Draw(3, 0);
                ctx->PSSetShader(far_ps.ptr, nullptr, 0);
            }
            else
            {
                ctx->VSSetShader(vs.ptr);
                ctx->GSSetShader(gs);
                ctx->PSSetShader(near_ps.ptr);
                ctx->Draw(3, 0);
                ctx->PSSetShader(far_ps.ptr);
            }
            ctx->Draw(3, 0);
            ctx->OMSetRenderTargets(0, nullptr, nullptr);
            if (resolve.ptr)
                for (UINT i = 0; i < t.color_layers; ++i)
                    ctx->ResolveSubresource(resolve.ptr, i, color.ptr, i, rgba);
            ctx->CopyResource(readback.ptr, resolve.ptr ? resolve.ptr : color.ptr);

            for (UINT i = 0; i < t.color_layers; ++i)
            {
                unsigned pixels[4] = {};
                if constexpr (Api::v11)
                {
                    D3D11_MAPPED_SUBRESOURCE map;
                    CHECK(ctx->Map(readback.ptr, i, D3D11_MAP_READ, 0, &map));
                    count_pixels(map.pData, map.RowPitch, pixels);
                    ctx->Unmap(readback.ptr, i);
                }
                else
                {
                    D3D10_MAPPED_TEXTURE2D map;
                    CHECK(readback->Map(i, D3D10_MAP_READ, 0, &map));
                    count_pixels(map.pData, map.RowPitch, pixels);
                    readback->Unmap(i);
                }
                std::printf("%s %s depth=%u rtv=%s dsv=%s slice=%u red=%u green=%u black=%u other=%u\n",
                        api, t.name, static_cast<unsigned>(depth_on), bound,
                        out_dsv.ptr == dsv.ptr ? "new" : out_dsv.ptr ? "other" : "null",
                        i, pixels[0], pixels[1], pixels[2], pixels[3]);
            }
        }
    }
    ctx->ClearState();
}

int main(int argc, char **argv)
{
    if (argc < 3 || argc > 4 || (std::strcmp(argv[2], "warp") && std::strcmp(argv[2], "hardware")))
    {
        std::fprintf(stderr, "probe <10.0|10.1-10_0|10.1-10_1|11-10_0|11-10_1|11-11_0> <warp|hardware> [case]\n");
        return 2;
    }
    const bool warp = !std::strcmp(argv[2], "warp");
    const char *api = argv[1], *filter = argc == 4 ? argv[3] : nullptr;
    const auto type10 = warp ? D3D10_DRIVER_TYPE_WARP : D3D10_DRIVER_TYPE_HARDWARE;
    if (!std::strcmp(api, "10.0"))
    {
        com<ID3D10Device> dev;
        CHECK(D3D10CreateDevice(nullptr, type10, nullptr, 0, D3D10_SDK_VERSION, &dev.ptr));
        run<d3d10>(dev.ptr, dev.ptr, api, filter);
    }
    else if (!std::strcmp(api, "10.1-10_0") || !std::strcmp(api, "10.1-10_1"))
    {
        com<ID3D10Device1> dev;
        const auto level = !std::strcmp(api, "10.1-10_0") ? D3D10_FEATURE_LEVEL_10_0 : D3D10_FEATURE_LEVEL_10_1;
        HMODULE module = LoadLibraryW(L"d3d10_1.dll");
        if (!module) return 2;
        auto create = reinterpret_cast<decltype(&D3D10CreateDevice1)>(
                reinterpret_cast<void *>(GetProcAddress(module, "D3D10CreateDevice1")));
        if (!create) return 2;
        CHECK(create(nullptr, type10, nullptr, 0, level, D3D10_1_SDK_VERSION, &dev.ptr));
        run<d3d10>(dev.ptr, dev.ptr, api, filter);
    }
    else
    {
        com<ID3D11Device> dev;
        com<ID3D11DeviceContext> ctx;
        const auto type = warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE;
        D3D_FEATURE_LEVEL level;
        if (!std::strcmp(api, "11-10_0")) level = D3D_FEATURE_LEVEL_10_0;
        else if (!std::strcmp(api, "11-10_1")) level = D3D_FEATURE_LEVEL_10_1;
        else if (!std::strcmp(api, "11-11_0")) level = D3D_FEATURE_LEVEL_11_0;
        else return 2;
        CHECK(D3D11CreateDevice(nullptr, type, nullptr, 0, &level, 1,
                D3D11_SDK_VERSION, &dev.ptr, nullptr, &ctx.ptr));
        run<d3d11>(dev.ptr, ctx.ptr, api, filter);
    }
}
