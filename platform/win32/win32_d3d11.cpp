// Direct3D 11 implementation of engine/gfx/gfx.h.
#include "win32_internal.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_5.h>
#include <stdio.h>

#include "../../engine/base/log.h"
#include "../../engine/gfx/gfx.h"

namespace {

template <class T> void safe_release(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

struct BufferRec {
    bool used = false;
    ID3D11Buffer* buf = nullptr;
    usize size = 0;
    gfx::BufferType type = gfx::BufferType::Vertex;
    gfx::Usage usage = gfx::Usage::Immutable;
};

struct TextureRec {
    bool used = false;
    ID3D11Texture2D* tex = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    ID3D11DepthStencilView* dsv = nullptr;
    i32 w = 0, h = 0;
    gfx::Format format = gfx::Format::RGBA8;
    bool mips = false;
    i32 samples = 1;
};

struct PipelineRec {
    bool used = false;
    gfx::PipelineDesc desc;
    char shader[64] = {};
    i64 shader_mtime = 0;
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11InputLayout* layout = nullptr;
    ID3D11BlendState* blend = nullptr;
    ID3D11RasterizerState* raster = nullptr;
    ID3D11DepthStencilState* depth = nullptr;
};

struct State {
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    IDXGISwapChain1* swapchain = nullptr;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_10_0;
    bool tearing = false;
    bool flip_model = true;
    StrBuf adapter;

    ID3D11Texture2D* bb_tex = nullptr;
    ID3D11RenderTargetView* bb_rtv = nullptr;
    ID3D11Texture2D* bb_depth_tex = nullptr;
    ID3D11DepthStencilView* bb_dsv = nullptr;
    i32 bb_w = 0, bb_h = 0;

    ID3D11SamplerState* samplers[4][2] = {};  // [gfx::Filter][gfx::Wrap]

    Array<BufferRec> buffers;
    Array<TextureRec> textures;
    Array<PipelineRec> pipelines;

    pD3DCompile compile = nullptr;
    HMODULE compiler_dll = nullptr;

    gfx::Stats stats, last_stats;

    // GPU timing: a ring of query sets, read back a few frames later.
    struct GpuFrame {
        ID3D11Query* disjoint = nullptr;
        ID3D11Query* ts[gfx::GPU_MARK_COUNT] = {};
        bool written[gfx::GPU_MARK_COUNT] = {};
        bool pending = false;
    };
    GpuFrame gpu[4];
    u32 gpu_cur = 0;
    bool gpu_on = false, gpu_in_frame = false, gpu_valid = false;
    f64 gpu_ms[gfx::GPU_MARK_COUNT] = {};
    // Headless: event queries that keep the CPU at most two frames ahead (as a swap chain would).
    ID3D11Query* fence[2] = {};
    u32 fence_i = 0;

    DXGI_FORMAT index_format = DXGI_FORMAT_R32_UINT;
    u32 stride = 0;
    u32 instance_stride = 0;
};

State g;

DXGI_FORMAT dxgi_format(gfx::Format f) {
    switch (f) {
        case gfx::Format::R8: return DXGI_FORMAT_R8_UNORM;
        case gfx::Format::RGBA8: return DXGI_FORMAT_R8G8B8A8_UNORM;
        case gfx::Format::RGBA8_SRGB: return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        case gfx::Format::RGBA16F: return DXGI_FORMAT_R16G16B16A16_FLOAT;
        case gfx::Format::R32F: return DXGI_FORMAT_R32_FLOAT;
        case gfx::Format::Depth32F: return DXGI_FORMAT_R32_TYPELESS;
        case gfx::Format::RG11B10F: return DXGI_FORMAT_R11G11B10_FLOAT;
    }
    return DXGI_FORMAT_R8G8B8A8_UNORM;
}

u32 format_bytes(gfx::Format f) {
    switch (f) {
        case gfx::Format::R8: return 1;
        case gfx::Format::RGBA8:
        case gfx::Format::RGBA8_SRGB:
        case gfx::Format::R32F:
        case gfx::Format::Depth32F:
        case gfx::Format::RG11B10F: return 4;
        case gfx::Format::RGBA16F: return 8;
    }
    return 4;
}

template <class T> u32 alloc_slot(Array<T>& arr) {
    if (arr.count == 0) arr.push();  // slot 0 is "no resource"
    for (u32 i = 1; i < arr.count; i++)
        if (!arr[i].used) return i;
    arr.push();
    return arr.count - 1;
}

void check(HRESULT hr, const char* what) {
    if (FAILED(hr)) fatal_error("Graphics error in %s (0x%08lx)", what, (unsigned long)hr);
}

bool create_backbuffer_views() {
    if (g.swapchain) {
        if (FAILED(g.swapchain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&g.bb_tex))) return false;
        D3D11_TEXTURE2D_DESC d;
        g.bb_tex->GetDesc(&d);
        g.bb_w = (i32)d.Width;
        g.bb_h = (i32)d.Height;
    } else {
        D3D11_TEXTURE2D_DESC d = {};
        d.Width = (UINT)g.bb_w;
        d.Height = (UINT)g.bb_h;
        d.MipLevels = 1;
        d.ArraySize = 1;
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_RENDER_TARGET;
        if (FAILED(g.device->CreateTexture2D(&d, nullptr, &g.bb_tex))) return false;
    }
    if (FAILED(g.device->CreateRenderTargetView(g.bb_tex, nullptr, &g.bb_rtv))) return false;

    D3D11_TEXTURE2D_DESC dd = {};
    dd.Width = (UINT)g.bb_w;
    dd.Height = (UINT)g.bb_h;
    dd.MipLevels = 1;
    dd.ArraySize = 1;
    dd.Format = DXGI_FORMAT_D32_FLOAT;
    dd.SampleDesc.Count = 1;
    dd.Usage = D3D11_USAGE_DEFAULT;
    dd.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    if (FAILED(g.device->CreateTexture2D(&dd, nullptr, &g.bb_depth_tex))) return false;
    if (FAILED(g.device->CreateDepthStencilView(g.bb_depth_tex, nullptr, &g.bb_dsv))) return false;
    return true;
}

void release_backbuffer_views() {
    if (g.ctx) g.ctx->OMSetRenderTargets(0, nullptr, nullptr);
    safe_release(g.bb_rtv);
    safe_release(g.bb_tex);
    safe_release(g.bb_dsv);
    safe_release(g.bb_depth_tex);
}

StrBuf shader_path(const char* name) {
    StrBuf p = str_copy(plat::game_data_dir());
    p.appendf("\\shaders\\%s.hlsl", name);
    return p;
}

// Compiled shader stages, kept for the run and on disk (user folder, shader-cache) under a hash of the
// source, entry point, profile and flags: the same stage is compiled once (several pipelines share
// mesh.hlsl's pixel shader) and later runs skip the compiler.
struct ShaderBin {
    u64 key = 0;
    Array<u8> code;
};
Array<ShaderBin> g_shader_bins;

u64 fnv1a64(u64 h, const void* data, usize n) {
    const u8* p = (const u8*)data;
    for (usize i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

bool compile_stage(const StrBuf& src, const StrBuf& path, const char* name, const char* entry, const char* profile,
                   UINT flags, Array<u8>* out) {
    u64 key = 14695981039346656037ull;
    key = fnv1a64(key, src.c_str(), src.len());
    key = fnv1a64(key, entry, strlen(entry) + 1);
    key = fnv1a64(key, profile, strlen(profile) + 1);
    key = fnv1a64(key, &flags, sizeof(flags));
    for (const ShaderBin& b : g_shader_bins)
        if (b.key == key) {
            out->copy_from(b.code);
            return true;
        }
    StrBuf file = str_copy(plat::user_data_dir());
    // name-entry-profile-flags-hash.bin: a new version replaces the old one (debug and release builds,
    // whose flags differ, keep their own).
    StrBuf prefix = str_format("%s-%s-%s-%x-", name, entry, profile, (unsigned)flags);
    StrBuf mine = str_format("%s%016llx.bin", prefix.c_str(), (unsigned long long)key);
    file.appendf("\\shader-cache\\%s", mine.c_str());
    Array<u8> code;
    if (!plat::file_read(file.str(), &code) || code.count < 16) {
        code.clear();
        ID3DBlob* blob = nullptr;
        ID3DBlob* err = nullptr;
        HRESULT hr = g.compile(src.c_str(), src.len(), path.c_str(), nullptr, nullptr, entry, profile, flags, 0, &blob, &err);
        if (FAILED(hr)) {
            LOG_ERROR("Shader %s (%s): %s", name, entry, err ? (const char*)err->GetBufferPointer() : "failed");
            safe_release(err);
            return false;
        }
        safe_release(err);
        code.push_many((const u8*)blob->GetBufferPointer(), (u32)blob->GetBufferSize());
        safe_release(blob);
        StrBuf dir = str_copy(plat::user_data_dir());
        dir.append("\\shader-cache");
        plat::dir_create_all(dir.str());
        // Older versions of this stage are not needed any more.
        Array<StrBuf> names;
        if (plat::dir_list(dir.str(), &names))
            for (const StrBuf& n : names)
                if (str_starts_with(n.str(), prefix.str()) && !str_eq(n.str(), mine.str())) {
                    StrBuf old_file = str_copy(dir.str());
                    old_file.appendf("\\%s", n.c_str());
                    plat::file_delete(old_file.str());
                }
        plat::file_write_atomic(file.str(), code.data, code.count);
    }
    ShaderBin& b = g_shader_bins.push();
    b.key = key;
    b.code.copy_from(code);
    out->copy_from(code);
    return true;
}

// Compiles both stages; returns false (keeping old shaders) on error.
bool compile_pipeline_shaders(PipelineRec& rec) {
    if (!g.compile) return false;
    StrBuf path = shader_path(rec.shader);
    StrBuf src;
    if (!plat::file_read_text(path.str(), &src)) {
        LOG_ERROR("Shader file missing: %s", path.c_str());
        return false;
    }
    bool sm5 = g.level >= D3D_FEATURE_LEVEL_11_0;
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#ifdef NDEBUG
    flags |= D3DCOMPILE_OPTIMIZATION_LEVEL3;
#else
    flags |= D3DCOMPILE_DEBUG;
#endif
    Array<u8> vs_code, ps_code;
    if (!compile_stage(src, path, rec.shader, rec.desc.vs_entry ? rec.desc.vs_entry : "vs_main", sm5 ? "vs_5_0" : "vs_4_0",
                       flags, &vs_code) ||
        !compile_stage(src, path, rec.shader, "ps_main", sm5 ? "ps_5_0" : "ps_4_0", flags, &ps_code))
        return false;

    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11InputLayout* layout = nullptr;
    bool ok = SUCCEEDED(g.device->CreateVertexShader(vs_code.data, vs_code.count, nullptr, &vs)) &&
              SUCCEEDED(g.device->CreatePixelShader(ps_code.data, ps_code.count, nullptr, &ps));
    if (ok && rec.desc.attr_count > 0) {
        D3D11_INPUT_ELEMENT_DESC el[12];
        for (u32 i = 0; i < rec.desc.attr_count; i++) {
            const gfx::VertexAttr& a = rec.desc.attrs[i];
            el[i] = {};
            el[i].SemanticName = a.semantic;
            el[i].SemanticIndex = a.semantic_index;
            switch (a.format) {
                case gfx::VertexFormat::Float1: el[i].Format = DXGI_FORMAT_R32_FLOAT; break;
                case gfx::VertexFormat::Float2: el[i].Format = DXGI_FORMAT_R32G32_FLOAT; break;
                case gfx::VertexFormat::Float3: el[i].Format = DXGI_FORMAT_R32G32B32_FLOAT; break;
                case gfx::VertexFormat::Float4: el[i].Format = DXGI_FORMAT_R32G32B32A32_FLOAT; break;
                case gfx::VertexFormat::UByte4Norm: el[i].Format = DXGI_FORMAT_R8G8B8A8_UNORM; break;
            }
            el[i].InputSlot = a.slot;
            el[i].AlignedByteOffset = a.offset;
            el[i].InputSlotClass = a.slot ? D3D11_INPUT_PER_INSTANCE_DATA : D3D11_INPUT_PER_VERTEX_DATA;
            el[i].InstanceDataStepRate = a.slot ? 1 : 0;
        }
        ok = SUCCEEDED(g.device->CreateInputLayout(el, rec.desc.attr_count, vs_code.data, vs_code.count, &layout));
    }
    if (!ok) {
        LOG_ERROR("Could not create shader objects for %s", rec.shader);
        safe_release(vs);
        safe_release(ps);
        safe_release(layout);
        return false;
    }
    safe_release(rec.vs);
    safe_release(rec.ps);
    safe_release(rec.layout);
    rec.vs = vs;
    rec.ps = ps;
    rec.layout = layout;
    rec.shader_mtime = plat::file_mtime(path.str());
    return true;
}

void gpu_release() {
    for (State::GpuFrame& f : g.gpu) {
        safe_release(f.disjoint);
        for (ID3D11Query*& q : f.ts) safe_release(q);
        f.pending = false;
    }
    for (ID3D11Query*& q : g.fence) safe_release(q);
    g.gpu_in_frame = false;
    g.gpu_valid = false;
}

// Reads the finished query sets, oldest first (never waits; a set that is not ready yet is tried
// again next frame).
void gpu_collect() {
    for (u32 n = 0; n < ARRAY_COUNT(g.gpu); n++) {
        State::GpuFrame& f = g.gpu[(g.gpu_cur + n) % ARRAY_COUNT(g.gpu)];
        if (!f.pending) continue;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj;
        if (g.ctx->GetData(f.disjoint, &dj, sizeof(dj), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) break;
        u64 t[gfx::GPU_MARK_COUNT] = {};
        bool ready = true;
        for (u32 i = 0; i < gfx::GPU_MARK_COUNT && ready; i++)
            if (f.written[i] && g.ctx->GetData(f.ts[i], &t[i], sizeof(u64), 0) != S_OK) ready = false;
        if (!ready) break;
        f.pending = false;
        if (dj.Disjoint || dj.Frequency == 0) continue;
        u64 prev = t[0];
        for (u32 i = 0; i < gfx::GPU_MARK_COUNT; i++) {
            if (!f.written[i]) {
                g.gpu_ms[i] = 0;
                continue;
            }
            g.gpu_ms[i] = t[i] >= prev ? (f64)(t[i] - prev) * 1000.0 / (f64)dj.Frequency : 0.0;
            prev = t[i];
        }
        g.gpu_valid = true;
    }
}

}  // namespace

namespace win32 {

bool gfx_init(HWND hwnd, i32 width, i32 height, bool warp, bool debug_layer) {
    g.compiler_dll = LoadLibraryW(L"d3dcompiler_47.dll");
    if (g.compiler_dll) g.compile = (pD3DCompile)(void*)GetProcAddress(g.compiler_dll, "D3DCompile");
    if (!g.compile) {
        LOG_ERROR("d3dcompiler_47.dll is missing");
        return false;
    }

    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                        D3D_FEATURE_LEVEL_10_0};
    UINT flags = 0;
    if (debug_layer) flags |= D3D11_CREATE_DEVICE_DEBUG;
    D3D_DRIVER_TYPE type = warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE;
    HRESULT hr = D3D11CreateDevice(nullptr, type, nullptr, flags, levels, ARRAY_COUNT(levels), D3D11_SDK_VERSION,
                                   &g.device, &g.level, &g.ctx);
    if (FAILED(hr) && (flags & D3D11_CREATE_DEVICE_DEBUG)) {
        LOG_WARN("Direct3D debug layer not installed, continuing without it");
        flags &= ~D3D11_CREATE_DEVICE_DEBUG;
        hr = D3D11CreateDevice(nullptr, type, nullptr, flags, levels, ARRAY_COUNT(levels), D3D11_SDK_VERSION, &g.device,
                               &g.level, &g.ctx);
    }
    if (FAILED(hr) && levels[0] == D3D_FEATURE_LEVEL_11_1) {
        // Windows versions without 11.1 reject the whole list.
        hr = D3D11CreateDevice(nullptr, type, nullptr, flags, levels + 1, ARRAY_COUNT(levels) - 1, D3D11_SDK_VERSION,
                               &g.device, &g.level, &g.ctx);
    }
    if (FAILED(hr) && !warp) {
        LOG_WARN("No hardware Direct3D 11 device (0x%08lx), using software rendering", (unsigned long)hr);
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, levels + 1, ARRAY_COUNT(levels) - 1,
                               D3D11_SDK_VERSION, &g.device, &g.level, &g.ctx);
    }
    if (FAILED(hr)) {
        LOG_ERROR("Direct3D 11 is not available (0x%08lx)", (unsigned long)hr);
        return false;
    }

    IDXGIDevice* dxgi_dev = nullptr;
    IDXGIAdapter* adapter = nullptr;
    IDXGIFactory2* factory = nullptr;
    g.device->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgi_dev);
    if (dxgi_dev) dxgi_dev->GetAdapter(&adapter);
    if (adapter) {
        DXGI_ADAPTER_DESC ad;
        if (SUCCEEDED(adapter->GetDesc(&ad))) narrow(ad.Description, &g.adapter);
        adapter->GetParent(__uuidof(IDXGIFactory2), (void**)&factory);
    }
    LOG_INFO("Graphics: %s, feature level %x", g.adapter.c_str(), (unsigned)g.level);

    if (hwnd) {
        if (!factory) {
            LOG_ERROR("DXGI 1.2 is required (Windows 8 or newer)");
            return false;
        }
        // Tearing support (for an unlimited frame rate with VSync off).
        IDXGIFactory5* f5 = nullptr;
        if (SUCCEEDED(factory->QueryInterface(__uuidof(IDXGIFactory5), (void**)&f5)) && f5) {
            BOOL allow = FALSE;
            if (SUCCEEDED(f5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allow, sizeof(allow))) && allow)
                g.tearing = true;
            f5->Release();
        }
        DXGI_SWAP_CHAIN_DESC1 sd = {};
        sd.Width = 0;
        sd.Height = 0;
        sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.SampleDesc.Count = 1;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.BufferCount = 2;
        sd.Scaling = DXGI_SCALING_STRETCH;
        sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        sd.Flags = g.tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u;
        hr = factory->CreateSwapChainForHwnd(g.device, hwnd, &sd, nullptr, nullptr, &g.swapchain);
        if (FAILED(hr)) {
            LOG_WARN("Flip-model swap chain not available, using the older model");
            g.flip_model = false;
            g.tearing = false;
            sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
            sd.BufferCount = 1;
            sd.Flags = 0;
            hr = factory->CreateSwapChainForHwnd(g.device, hwnd, &sd, nullptr, nullptr, &g.swapchain);
        }
        if (FAILED(hr)) {
            LOG_ERROR("Could not create the swap chain (0x%08lx)", (unsigned long)hr);
            return false;
        }
        factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    } else {
        g.bb_w = Max(1, width);
        g.bb_h = Max(1, height);
    }
    safe_release(factory);
    safe_release(adapter);
    safe_release(dxgi_dev);

    if (!create_backbuffer_views()) {
        LOG_ERROR("Could not create the back buffer");
        return false;
    }

    for (int f = 0; f < 4; f++) {
        for (int w = 0; w < 2; w++) {
            D3D11_SAMPLER_DESC s = {};
            s.Filter = f == 0   ? D3D11_FILTER_MIN_MAG_MIP_LINEAR
                       : f == 1 ? D3D11_FILTER_MIN_MAG_MIP_POINT
                       : f == 2 ? D3D11_FILTER_ANISOTROPIC
                                : D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
            D3D11_TEXTURE_ADDRESS_MODE m = w == 0 ? D3D11_TEXTURE_ADDRESS_CLAMP : D3D11_TEXTURE_ADDRESS_WRAP;
            s.AddressU = s.AddressV = s.AddressW = m;
            s.MaxAnisotropy = f == 2 ? 8 : 1;
            s.ComparisonFunc = f == 3 ? D3D11_COMPARISON_LESS_EQUAL : D3D11_COMPARISON_NEVER;
            s.MinLOD = 0;
            s.MaxLOD = D3D11_FLOAT32_MAX;
            check(g.device->CreateSamplerState(&s, &g.samplers[f][w]), "CreateSamplerState");
        }
    }
    return true;
}

void gfx_resize(i32 width, i32 height) {
    if (!g.device || width <= 0 || height <= 0) return;
    if (width == g.bb_w && height == g.bb_h) return;
    release_backbuffer_views();
    if (g.swapchain) {
        HRESULT hr = g.swapchain->ResizeBuffers(0, (UINT)width, (UINT)height, DXGI_FORMAT_UNKNOWN,
                                                g.tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u);
        check(hr, "ResizeBuffers");
    } else {
        g.bb_w = width;
        g.bb_h = height;
    }
    if (!create_backbuffer_views()) fatal_error("Could not recreate the back buffer after a resize");
}

void gfx_begin_frame() {
    g.last_stats = g.stats;
    g.stats = gfx::Stats();
    gpu_collect();
    g.gpu_in_frame = false;
    if (g.gpu_on) {
        State::GpuFrame& f = g.gpu[g.gpu_cur];
        if (!f.pending && f.disjoint) {
            g.ctx->Begin(f.disjoint);
            for (bool& w : f.written) w = false;
            g.gpu_in_frame = true;
            gfx::gpu_mark(gfx::GPU_MARK_START);
        }
    }
    f32 black[4] = {0, 0, 0, 1};
    gfx::begin_pass(gfx::Texture(), gfx::Texture(), black, true);
}

bool gfx_present(bool vsync) {
    if (g.gpu_in_frame) {
        gfx::gpu_mark(gfx::GPU_MARK_END);
        State::GpuFrame& f = g.gpu[g.gpu_cur];
        g.ctx->End(f.disjoint);
        f.pending = true;
        g.gpu_cur = (g.gpu_cur + 1) % ARRAY_COUNT(g.gpu);
        g.gpu_in_frame = false;
    }
    if (!g.swapchain) {
        // No swap chain to pace the frames: wait for the frame before the previous one, so that the
        // CPU stays at most two frames ahead and frame times mean the same as in a window.
        ID3D11Query*& q = g.fence[g.fence_i];
        if (!q) {
            D3D11_QUERY_DESC qd = {D3D11_QUERY_EVENT, 0};
            g.device->CreateQuery(&qd, &q);
        } else {
            BOOL done = FALSE;
            while (g.ctx->GetData(q, &done, sizeof(done), 0) == S_FALSE) SwitchToThread();
        }
        if (q) g.ctx->End(q);
        g.fence_i = (g.fence_i + 1) % ARRAY_COUNT(g.fence);
        g.ctx->Flush();
        return true;
    }
    UINT flags = (!vsync && g.tearing) ? DXGI_PRESENT_ALLOW_TEARING : 0u;
    HRESULT hr = g.swapchain->Present(vsync ? 1 : 0, flags);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        HRESULT reason = g.device->GetDeviceRemovedReason();
        fatal_error("The graphics driver stopped responding (0x%08lx). Please restart the game.", (unsigned long)reason);
    }
    return SUCCEEDED(hr);
}

void gfx_shutdown() {
    if (!g.device) return;
    gpu_release();
    for (u32 i = 1; i < g.pipelines.count; i++) gfx::pipeline_destroy(gfx::Pipeline{i});
    for (u32 i = 1; i < g.textures.count; i++) gfx::texture_destroy(gfx::Texture{i});
    for (u32 i = 1; i < g.buffers.count; i++) gfx::buffer_destroy(gfx::Buffer{i});
    for (auto& row : g.samplers)
        for (auto& s : row) safe_release(s);
    release_backbuffer_views();
    safe_release(g.swapchain);
    if (g.ctx) g.ctx->ClearState();
    safe_release(g.ctx);
    safe_release(g.device);
    if (g.compiler_dll) FreeLibrary(g.compiler_dll);
    g.compiler_dll = nullptr;
    g.compile = nullptr;
}

}  // namespace win32

namespace gfx {

Buffer buffer_create(BufferType type, Usage usage, usize size, const void* initial) {
    if (type == BufferType::Constant) size = (size + 15) & ~(usize)15;
    D3D11_BUFFER_DESC d = {};
    d.ByteWidth = (UINT)size;
    d.Usage = usage == Usage::Dynamic ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_IMMUTABLE;
    d.CPUAccessFlags = usage == Usage::Dynamic ? D3D11_CPU_ACCESS_WRITE : 0;
    switch (type) {
        case BufferType::Vertex: d.BindFlags = D3D11_BIND_VERTEX_BUFFER; break;
        case BufferType::Index16:
        case BufferType::Index32: d.BindFlags = D3D11_BIND_INDEX_BUFFER; break;
        case BufferType::Constant: d.BindFlags = D3D11_BIND_CONSTANT_BUFFER; break;
    }
    if (usage == Usage::Immutable && !initial) fatal_error("Immutable buffer without data");
    D3D11_SUBRESOURCE_DATA init = {};
    init.pSysMem = initial;
    ID3D11Buffer* buf = nullptr;
    check(g.device->CreateBuffer(&d, initial ? &init : nullptr, &buf), "CreateBuffer");
    u32 slot = alloc_slot(g.buffers);
    BufferRec& r = g.buffers[slot];
    r.used = true;
    r.buf = buf;
    r.size = size;
    r.type = type;
    r.usage = usage;
    return Buffer{slot};
}

void buffer_update(Buffer b, const void* data, usize size) {
    if (!b.id || b.id >= g.buffers.count) return;
    BufferRec& r = g.buffers[b.id];
    if (r.usage != Usage::Dynamic || size > r.size) fatal_error("buffer_update: buffer too small or not dynamic");
    D3D11_MAPPED_SUBRESOURCE m;
    check(g.ctx->Map(r.buf, 0, D3D11_MAP_WRITE_DISCARD, 0, &m), "Map");
    memcpy(m.pData, data, size);
    g.ctx->Unmap(r.buf, 0);
}

void buffer_destroy(Buffer b) {
    if (!b.id || b.id >= g.buffers.count) return;
    BufferRec& r = g.buffers[b.id];
    safe_release(r.buf);
    r = BufferRec();
}

usize buffer_size(Buffer b) { return (b.id && b.id < g.buffers.count) ? g.buffers[b.id].size : 0; }

Texture texture_create(const TextureDesc& desc, const void* pixels) {
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = (UINT)desc.width;
    d.Height = (UINT)desc.height;
    d.MipLevels = desc.mipmaps ? 0 : 1;
    d.ArraySize = 1;
    d.Format = dxgi_format(desc.format);
    d.SampleDesc.Count = (UINT)Max(1, desc.samples);
    d.Usage = D3D11_USAGE_DEFAULT;
    bool depth = desc.format == Format::Depth32F;
    // Multisampled depth can only be read by shaders from feature level 10.1 on.
    bool readable = !(depth && desc.samples > 1 && g.level < D3D_FEATURE_LEVEL_10_1);
    d.BindFlags = depth ? D3D11_BIND_DEPTH_STENCIL : 0u;
    if (readable) d.BindFlags |= D3D11_BIND_SHADER_RESOURCE;
    if (!depth && (desc.render_target || desc.mipmaps)) d.BindFlags |= D3D11_BIND_RENDER_TARGET;
    if (desc.mipmaps) d.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;

    ID3D11Texture2D* tex = nullptr;
    D3D11_SUBRESOURCE_DATA init = {};
    init.pSysMem = pixels;
    init.SysMemPitch = (UINT)desc.width * format_bytes(desc.format);
    bool use_init = pixels && !desc.mipmaps;
    check(g.device->CreateTexture2D(&d, use_init ? &init : nullptr, &tex), "CreateTexture2D");

    u32 slot = alloc_slot(g.textures);
    TextureRec& r = g.textures[slot];
    r.used = true;
    r.tex = tex;
    r.w = desc.width;
    r.h = desc.height;
    r.format = desc.format;
    r.mips = desc.mipmaps;
    r.samples = Max(1, desc.samples);

    D3D11_SHADER_RESOURCE_VIEW_DESC sv = {};
    sv.Format = depth ? DXGI_FORMAT_R32_FLOAT : d.Format;
    sv.ViewDimension = r.samples > 1 ? D3D11_SRV_DIMENSION_TEXTURE2DMS : D3D11_SRV_DIMENSION_TEXTURE2D;
    sv.Texture2D.MipLevels = (UINT)-1;
    if (readable) check(g.device->CreateShaderResourceView(tex, &sv, &r.srv), "CreateShaderResourceView");
    if (depth) {
        D3D11_DEPTH_STENCIL_VIEW_DESC dv = {};
        dv.Format = DXGI_FORMAT_D32_FLOAT;
        dv.ViewDimension = r.samples > 1 ? D3D11_DSV_DIMENSION_TEXTURE2DMS : D3D11_DSV_DIMENSION_TEXTURE2D;
        check(g.device->CreateDepthStencilView(tex, &dv, &r.dsv), "CreateDepthStencilView");
    } else if (desc.render_target) {
        check(g.device->CreateRenderTargetView(tex, nullptr, &r.rtv), "CreateRenderTargetView");
    }
    if (pixels && desc.mipmaps) {
        g.ctx->UpdateSubresource(tex, 0, nullptr, pixels, init.SysMemPitch, 0);
        g.ctx->GenerateMips(r.srv);
    }
    return Texture{slot};
}

void texture_update(Texture t, i32 x, i32 y, i32 w, i32 h, const void* pixels, i32 row_bytes) {
    if (!t.id || t.id >= g.textures.count || w <= 0 || h <= 0) return;
    TextureRec& r = g.textures[t.id];
    D3D11_BOX box = {(UINT)x, (UINT)y, 0, (UINT)(x + w), (UINT)(y + h), 1};
    g.ctx->UpdateSubresource(r.tex, 0, &box, pixels, (UINT)row_bytes, 0);
    if (r.mips) g.ctx->GenerateMips(r.srv);
}

void texture_destroy(Texture t) {
    if (!t.id || t.id >= g.textures.count) return;
    TextureRec& r = g.textures[t.id];
    safe_release(r.srv);
    safe_release(r.rtv);
    safe_release(r.dsv);
    safe_release(r.tex);
    r = TextureRec();
}

void texture_size(Texture t, i32* w, i32* h) {
    if (!t.id || t.id >= g.textures.count) {
        *w = *h = 0;
        return;
    }
    *w = g.textures[t.id].w;
    *h = g.textures[t.id].h;
}

Pipeline pipeline_create(const PipelineDesc& desc) {
    u32 slot = alloc_slot(g.pipelines);
    PipelineRec& r = g.pipelines[slot];
    r.used = true;
    r.desc = desc;
    snprintf(r.shader, sizeof(r.shader), "%s", desc.shader ? desc.shader : "");
    r.desc.shader = r.shader;
    if (!compile_pipeline_shaders(r)) fatal_error("Could not build shader '%s' (see log.txt)", r.shader);

    D3D11_BLEND_DESC bd = {};
    D3D11_RENDER_TARGET_BLEND_DESC& rt = bd.RenderTarget[0];
    rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    switch (desc.blend) {
        case Blend::Opaque: rt.BlendEnable = FALSE; break;
        case Blend::Alpha:
            rt.BlendEnable = TRUE;
            rt.SrcBlend = D3D11_BLEND_SRC_ALPHA;
            rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
            rt.SrcBlendAlpha = D3D11_BLEND_ONE;
            rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
            break;
        case Blend::Premultiplied:
            rt.BlendEnable = TRUE;
            rt.SrcBlend = D3D11_BLEND_ONE;
            rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
            rt.SrcBlendAlpha = D3D11_BLEND_ONE;
            rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
            break;
        case Blend::Additive:
            rt.BlendEnable = TRUE;
            rt.SrcBlend = D3D11_BLEND_ONE;
            rt.DestBlend = D3D11_BLEND_ONE;
            rt.SrcBlendAlpha = D3D11_BLEND_ONE;
            rt.DestBlendAlpha = D3D11_BLEND_ONE;
            break;
    }
    rt.BlendOp = rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    check(g.device->CreateBlendState(&bd, &r.blend), "CreateBlendState");

    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = desc.wireframe ? D3D11_FILL_WIREFRAME : D3D11_FILL_SOLID;
    rd.CullMode = desc.cull == Cull::None ? D3D11_CULL_NONE : desc.cull == Cull::Back ? D3D11_CULL_BACK : D3D11_CULL_FRONT;
    rd.FrontCounterClockwise = TRUE;  // right-handed, counter-clockwise front faces
    rd.DepthClipEnable = desc.depth_clip ? TRUE : FALSE;
    rd.DepthBias = desc.depth_bias;
    rd.SlopeScaledDepthBias = desc.slope_depth_bias;
    rd.DepthBiasClamp = 0.0f;
    rd.ScissorEnable = desc.scissor ? TRUE : FALSE;
    rd.MultisampleEnable = desc.samples > 1 ? TRUE : FALSE;
    rd.AntialiasedLineEnable = FALSE;
    check(g.device->CreateRasterizerState(&rd, &r.raster), "CreateRasterizerState");

    D3D11_DEPTH_STENCIL_DESC dd = {};
    dd.DepthEnable = desc.depth != Depth::None;
    dd.DepthWriteMask = (desc.depth == Depth::TestWrite || desc.depth == Depth::TestGreaterWrite) ? D3D11_DEPTH_WRITE_MASK_ALL
                                                                                                  : D3D11_DEPTH_WRITE_MASK_ZERO;
    dd.DepthFunc = (desc.depth == Depth::TestGreater || desc.depth == Depth::TestGreaterWrite) ? D3D11_COMPARISON_GREATER_EQUAL
                                                                                              : D3D11_COMPARISON_LESS_EQUAL;
    check(g.device->CreateDepthStencilState(&dd, &r.depth), "CreateDepthStencilState");
    return Pipeline{slot};
}

void pipeline_destroy(Pipeline p) {
    if (!p.id || p.id >= g.pipelines.count) return;
    PipelineRec& r = g.pipelines[p.id];
    safe_release(r.vs);
    safe_release(r.ps);
    safe_release(r.layout);
    safe_release(r.blend);
    safe_release(r.raster);
    safe_release(r.depth);
    r = PipelineRec();
}

void backbuffer_size(i32* w, i32* h) {
    *w = g.bb_w;
    *h = g.bb_h;
}

void begin_pass(Texture color, Texture depth, const f32* clear_rgba, bool clear_depth, f32 depth_value) {
    ID3D11RenderTargetView* rtv = g.bb_rtv;
    ID3D11DepthStencilView* dsv = g.bb_dsv;
    i32 w = g.bb_w, h = g.bb_h;
    if (color.id && color.id < g.textures.count) {
        rtv = g.textures[color.id].rtv;
        w = g.textures[color.id].w;
        h = g.textures[color.id].h;
        dsv = nullptr;
    }
    if (depth.id && depth.id < g.textures.count) {
        dsv = g.textures[depth.id].dsv;
        if (!color.id) {  // depth-only pass
            rtv = nullptr;
            w = g.textures[depth.id].w;
            h = g.textures[depth.id].h;
        }
    }
    // Shader inputs that are about to become targets would be unbound by the runtime with a warning.
    ID3D11ShaderResourceView* none[4] = {};
    g.ctx->PSSetShaderResources(0, 4, none);
    g.ctx->VSSetShaderResources(0, 4, none);
    g.ctx->OMSetRenderTargets(rtv ? 1 : 0, rtv ? &rtv : nullptr, dsv);
    if (clear_rgba && rtv) g.ctx->ClearRenderTargetView(rtv, clear_rgba);
    if (clear_depth && dsv) g.ctx->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH, depth_value, 0);
    set_viewport(0, 0, (f32)w, (f32)h);
    set_scissor(0, 0, w, h);
}

void set_viewport(f32 x, f32 y, f32 w, f32 h) {
    D3D11_VIEWPORT vp = {x, y, w, h, 0.0f, 1.0f};
    g.ctx->RSSetViewports(1, &vp);
}

void set_scissor(i32 x, i32 y, i32 w, i32 h) {
    D3D11_RECT r = {x, y, x + w, y + h};
    g.ctx->RSSetScissorRects(1, &r);
}

void bind_pipeline(Pipeline p) {
    if (!p.id || p.id >= g.pipelines.count) return;
    PipelineRec& r = g.pipelines[p.id];
    g.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g.ctx->IASetInputLayout(r.layout);
    g.ctx->VSSetShader(r.vs, nullptr, 0);
    g.ctx->PSSetShader(r.ps, nullptr, 0);
    f32 bf[4] = {0, 0, 0, 0};
    g.ctx->OMSetBlendState(r.blend, bf, 0xFFFFFFFFu);
    g.ctx->RSSetState(r.raster);
    g.ctx->OMSetDepthStencilState(r.depth, 0);
    g.stride = r.desc.stride;  // used by bind_vertex_buffer
    g.instance_stride = r.desc.instance_stride;  // used by bind_instance_buffer
}

void bind_vertex_buffer(Buffer b, u32 offset) {
    if (!b.id || b.id >= g.buffers.count) return;
    UINT stride = g.stride;
    UINT off = offset;
    g.ctx->IASetVertexBuffers(0, 1, &g.buffers[b.id].buf, &stride, &off);
}

void bind_instance_buffer(Buffer b, u32 offset) {
    if (!b.id || b.id >= g.buffers.count) return;
    UINT stride = g.instance_stride;
    UINT off = offset;
    g.ctx->IASetVertexBuffers(1, 1, &g.buffers[b.id].buf, &stride, &off);
}

void bind_index_buffer(Buffer b, u32 offset) {
    if (!b.id || b.id >= g.buffers.count) return;
    BufferRec& r = g.buffers[b.id];
    g.index_format = r.type == BufferType::Index16 ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT;
    g.ctx->IASetIndexBuffer(r.buf, g.index_format, offset);
}

void bind_constants(u32 slot, Buffer b) {
    if (!b.id || b.id >= g.buffers.count) return;
    g.ctx->VSSetConstantBuffers(slot, 1, &g.buffers[b.id].buf);
    g.ctx->PSSetConstantBuffers(slot, 1, &g.buffers[b.id].buf);
}

void bind_texture(u32 slot, Texture t, Filter filter, Wrap wrap) {
    ID3D11ShaderResourceView* srv = (t.id && t.id < g.textures.count) ? g.textures[t.id].srv : nullptr;
    g.ctx->PSSetShaderResources(slot, 1, &srv);
    g.ctx->VSSetShaderResources(slot, 1, &srv);
    ID3D11SamplerState* s = g.samplers[(int)filter][(int)wrap];
    g.ctx->PSSetSamplers(slot, 1, &s);
    g.ctx->VSSetSamplers(slot, 1, &s);
}

void draw(u32 count, u32 first) {
    g.ctx->Draw(count, first);
    g.stats.draw_calls++;
    g.stats.triangles += count / 3;
}

void draw_indexed(u32 count, u32 first_index, i32 base_vertex) {
    g.ctx->DrawIndexed(count, first_index, base_vertex);
    g.stats.draw_calls++;
    g.stats.triangles += count / 3;
}

void draw_indexed_instanced(u32 count, u32 first_index, i32 base_vertex, u32 instances, u32 first_instance) {
    if (!instances) return;
    g.ctx->DrawIndexedInstanced(count, instances, first_index, base_vertex, first_instance);
    g.stats.draw_calls++;
    g.stats.triangles += count / 3 * instances;
}

void resolve(Texture src, Texture dst) {
    if (!src.id || !dst.id) return;
    TextureRec& s = g.textures[src.id];
    ID3D11Texture2D* target = dst.id ? g.textures[dst.id].tex : g.bb_tex;
    g.ctx->ResolveSubresource(target, 0, s.tex, 0, dxgi_format(s.format));
}

i32 msaa_supported(Format color, Format depth, i32 wanted) {
    DXGI_FORMAT cf = dxgi_format(color);
    DXGI_FORMAT df = depth == Format::Depth32F ? DXGI_FORMAT_D32_FLOAT : dxgi_format(depth);
    for (i32 n = 8; n > 1; n /= 2) {
        if (n > wanted) continue;
        UINT qc = 0, qd = 0;
        if (SUCCEEDED(g.device->CheckMultisampleQualityLevels(cf, (UINT)n, &qc)) && qc > 0 &&
            SUCCEEDED(g.device->CheckMultisampleQualityLevels(df, (UINT)n, &qd)) && qd > 0)
            return n;
    }
    return 1;
}

Stats stats() { return g.last_stats; }

void gpu_timing_enable(bool on) {
    if (on == g.gpu_on || !g.device) return;
    g.gpu_on = on;
    if (!on) {
        for (State::GpuFrame& f : g.gpu) {
            safe_release(f.disjoint);
            for (ID3D11Query*& q : f.ts) safe_release(q);
            f.pending = false;
        }
        g.gpu_in_frame = false;
        g.gpu_valid = false;
        return;
    }
    for (State::GpuFrame& f : g.gpu) {
        D3D11_QUERY_DESC qd = {D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
        if (FAILED(g.device->CreateQuery(&qd, &f.disjoint))) f.disjoint = nullptr;
        qd.Query = D3D11_QUERY_TIMESTAMP;
        for (ID3D11Query*& q : f.ts)
            if (FAILED(g.device->CreateQuery(&qd, &q))) q = nullptr;
        for (ID3D11Query* q : f.ts)
            if (!q) safe_release(f.disjoint);  // incomplete set: never used
    }
}

void gpu_mark(GpuMark m) {
    if (!g.gpu_in_frame || (u32)m >= GPU_MARK_COUNT) return;
    State::GpuFrame& f = g.gpu[g.gpu_cur];
    g.ctx->End(f.ts[m]);
    f.written[m] = true;
}

bool gpu_times(f64 ms[GPU_MARK_COUNT]) {
    for (u32 i = 0; i < GPU_MARK_COUNT; i++) ms[i] = g.gpu_valid ? g.gpu_ms[i] : 0.0;
    return g.gpu_valid;
}

bool read_backbuffer(Array<u8>* rgba, i32* width, i32* height) {
    if (!g.bb_tex) return false;
    D3D11_TEXTURE2D_DESC d;
    g.bb_tex->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d.MiscFlags = 0;
    ID3D11Texture2D* staging = nullptr;
    if (FAILED(g.device->CreateTexture2D(&d, nullptr, &staging))) return false;
    g.ctx->CopyResource(staging, g.bb_tex);
    D3D11_MAPPED_SUBRESOURCE m;
    bool ok = false;
    if (SUCCEEDED(g.ctx->Map(staging, 0, D3D11_MAP_READ, 0, &m))) {
        rgba->resize(d.Width * d.Height * 4);
        for (UINT y = 0; y < d.Height; y++) memcpy(rgba->data + y * d.Width * 4, (u8*)m.pData + y * m.RowPitch, d.Width * 4);
        g.ctx->Unmap(staging, 0);
        *width = (i32)d.Width;
        *height = (i32)d.Height;
        ok = true;
    }
    staging->Release();
    return ok;
}

void reload_changed_shaders() {
    for (u32 i = 1; i < g.pipelines.count; i++) {
        PipelineRec& r = g.pipelines[i];
        if (!r.used) continue;
        StrBuf path = shader_path(r.shader);
        i64 mt = plat::file_mtime(path.str());
        if (mt != 0 && mt != r.shader_mtime) {
            if (compile_pipeline_shaders(r)) LOG_INFO("Reloaded shader %s", r.shader);
            else r.shader_mtime = mt;  // do not retry until it changes again
        }
    }
}

Str adapter_name() { return g.adapter.str(); }

}  // namespace gfx
