// ct_render_device_d3d11.cpp - D3D11 backend implementation (crisp::rhi).
//
// RHI2: off-screen rendering + readback, so the GPU output can be compared
// pixel by pixel against the CPU reference device
// (docs/ui/11-rhi-architecture.md section 11). RHI3 adds the window swap
// chain and present: the HWND is BORROWED from UI3's CtPlatformWindow - the
// RHI owns the swap chain, never the window (section 6).
//
// Design notes:
//  - the backend owns an INTERNAL STREAMING vertex buffer (section 4.6): the
//    caller never sees it, so a draw command cannot reference a foreign one;
//  - premultiplied alpha is the only blend mode (ONE / ONE_MINUS_SRC_ALPHA);
//  - scissor = the flush damage rect, so a damaged-region repaint does not
//    touch the rest of the persistent target;
//  - the two built-in shaders are compiled at creation (D3DCompile); failure
//    is reported as kDeviceCreationFailed rather than asserting;
//  - MinGW note: no __uuidof / no <wrl/client.h>; a 12-line ComPtr keeps the
//    COM types RAII without pulling in MSVC-only headers.
//
// Part of the CRISP project.

#ifdef CRISP_RHI_D3D11

#include "ct_render_device_d3d11.h"

#include <cstring>
#include <utility>
#include <vector>
#include <new>

#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi.h>
#include <dxgi1_2.h> // IDXGISwapChain1 / CreateSwapChainForHwnd (RHI3)
#include <windows.h> // HWND (the surface handle)

namespace crisp::rhi {

constexpr CtRhiSurfaceId kMaxRhiSurfaces = 4; ///< doc11 §12 four-window budget

namespace {

/// Minimal RAII COM pointer (MinGW has no CComPtr; <wrl/client.h> is
/// MSVC-only). Deliberately not a general-purpose smart pointer.
template <class T>
class ComPtr {
public:
    ComPtr() noexcept = default;
    ~ComPtr() { reset(); }

    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    // Movable: factories build a ComPtr locally and hand it to the
    // resource wrapper (ownership transfers, no AddRef).
    ComPtr(ComPtr&& other) noexcept : m_p(other.m_p) {
        other.m_p = nullptr;
    }
    ComPtr& operator=(ComPtr&& other) noexcept {
        if (this != &other) {
            reset();
            m_p = other.m_p;
            other.m_p = nullptr;
        }
        return *this;
    }

    T* get() const noexcept { return m_p; }
    T* operator->() const noexcept { return m_p; }
    explicit operator bool() const noexcept { return m_p != nullptr; }

    /// Address for a factory call (releases any previous object).
    T** put() noexcept {
        reset();
        return &m_p;
    }
    /// Address for a Replace-style call (Release in the callee).
    T** putReplace() noexcept { return &m_p; }

    void reset() noexcept {
        if (m_p) {
            m_p->Release();
            m_p = nullptr;
        }
    }

private:
    T* m_p = nullptr;
};

/// Create an owning ComPtr from a borrowed raw interface pointer.
template <class T>
ComPtr<T> retainComPtr(T* p) noexcept {
    ComPtr<T> out;
    if (p != nullptr) {
        p->AddRef();
        *out.put() = p;
    }
    return out;
}

/// Solid path: emit the interpolated premultiplied colour.
// Pixel -> NDC: cbuffer c0 carries (viewportW, viewportH, 0, 0). Without
// this the incoming device-pixel coordinates would be interpreted as NDC and
// the whole quad would sit outside the clip volume (the first run rendered
// nothing at all because of exactly that).
constexpr char kSolidShader[] = R"hlsl(
cbuffer Viewport : register(b0) { float2 viewportSize; float2 pad; };
struct VSIn  { float2 pos : POSITION; float2 uv : TEXCOORD0; float4 col : COLOR0; };
struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; float4 col : COLOR0; };
VSOut vsMain(VSIn i) {
    VSOut o;
    float2 ndc = (i.pos / viewportSize) * 2.0f - 1.0f;
    o.pos = float4(ndc.x, -ndc.y, 0.0f, 1.0f); // Y down (section 5.4)
    o.uv = i.uv;
    o.col = i.col;
    return o;
}
float4 psMain(VSOut i) : SV_Target { return i.col; }
)hlsl";

/// Glyph path: modulate the vertex colour by the R8 coverage sample.
constexpr char kGlyphShader[] = R"hlsl(
Texture2D<float> atlas : register(t0);
SamplerState smp : register(s0);
struct VSIn  { float2 pos : POSITION; float2 uv : TEXCOORD0; float4 col : COLOR0; };
struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; float4 col : COLOR0; };
cbuffer Viewport : register(b0) { float2 viewportSize; float2 pad; };
VSOut vsMain(VSIn i) {
    VSOut o;
    float2 ndc = (i.pos / viewportSize) * 2.0f - 1.0f;
    o.pos = float4(ndc.x, -ndc.y, 0.0f, 1.0f); // Y down (section 5.4)
    o.uv = i.uv;
    o.col = i.col;
    return o;
}
float4 psMain(VSOut i) : SV_Target {
    float cov = atlas.Sample(smp, i.uv);
    return float4(i.col.rgb * cov, i.col.a * cov);
}
)hlsl";

/// RHI7/D5: only UNORM solid, R8 glyph-atlas and sRGB solid pipelines exist.
/// An sRGB color target is never sampled; an R8 pipeline is atlas-only.
bool pipelineFormatValid(const CtRhiPipelineDesc& d) noexcept {
    const bool known = d.colorFormat == CtRhiPixelFormat::kRgba8Unorm ||
                       d.colorFormat == CtRhiPixelFormat::kR8Unorm ||
                       d.colorFormat == CtRhiPixelFormat::kRgba8UnormSrgb;
    const bool srgbSampling =
        d.colorFormat == CtRhiPixelFormat::kRgba8UnormSrgb && d.sampleTexture;
    const bool r8Solid =
        d.colorFormat == CtRhiPixelFormat::kR8Unorm && !d.sampleTexture;
    return known && !srgbSampling && !r8Solid;
}

/// Compile one shader stage. Returns nullptr on failure.
bool compile(const char* src, const char* entry, const char* target,
             ComPtr<ID3DBlob>& out) noexcept {
    if (FAILED(D3DCompile(src, std::strlen(src), nullptr, nullptr, nullptr, entry,
                          target, 0, 0, out.put(), nullptr)))
        return false;
    return out.get() != nullptr;
}

} // namespace

// ---------------------------------------------------------------------------
// Resource wrappers
// ---------------------------------------------------------------------------

namespace {

/// D3D11 texture (R8 or RGBA8), optionally with an RTV/SRV.
class CtD3D11Texture final : public CtRhiTexture {
public:
    CtD3D11Texture(const CtRhiTextureDesc& d, ComPtr<ID3D11Texture2D> tex,
                   ComPtr<ID3D11ShaderResourceView> srv,
                   ComPtr<ID3D11RenderTargetView> rtv)
        : m_desc(d), m_tex(std::move(tex)), m_srv(std::move(srv)),
          m_rtv(std::move(rtv)) {}

    const CtRhiTextureDesc& desc() const noexcept override { return m_desc; }

    ID3D11Texture2D* texture() const noexcept { return m_tex.get(); }
    ID3D11ShaderResourceView* srv() const noexcept { return m_srv.get(); }
    ID3D11RenderTargetView* rtv() const noexcept { return m_rtv.get(); }

private:
    CtRhiTextureDesc m_desc;
    ComPtr<ID3D11Texture2D> m_tex;
    ComPtr<ID3D11ShaderResourceView> m_srv;
    ComPtr<ID3D11RenderTargetView> m_rtv;
};

class CtD3D11Buffer final : public CtRhiBuffer {
public:
    CtD3D11Buffer(const CtRhiBufferDesc& d, ComPtr<ID3D11Buffer> buf)
        : m_desc(d), m_buf(std::move(buf)) {}
    const CtRhiBufferDesc& desc() const noexcept override { return m_desc; }
    ID3D11Buffer* buffer() const noexcept { return m_buf.get(); }

private:
    CtRhiBufferDesc m_desc;
    ComPtr<ID3D11Buffer> m_buf;
};

class CtD3D11Pipeline final : public CtRhiPipeline {
public:
    CtD3D11Pipeline(const CtRhiPipelineDesc& d, ComPtr<ID3D11VertexShader> vs,
                    ComPtr<ID3D11PixelShader> ps,
                    ComPtr<ID3D11InputLayout> layout, bool textured)
        : m_desc(d), m_vs(std::move(vs)), m_ps(std::move(ps)),
          m_layout(std::move(layout)), m_textured(textured) {}

    ID3D11VertexShader* vs() const noexcept { return m_vs.get(); }
    ID3D11PixelShader* ps() const noexcept { return m_ps.get(); }
    ID3D11InputLayout* layout() const noexcept { return m_layout.get(); }
    bool textured() const noexcept { return m_textured; }

private:
    CtRhiPipelineDesc m_desc;
    ComPtr<ID3D11VertexShader> m_vs;
    ComPtr<ID3D11PixelShader> m_ps;
    ComPtr<ID3D11InputLayout> m_layout;
    bool m_textured = false;
};

} // namespace

// ---------------------------------------------------------------------------
// Device
// ---------------------------------------------------------------------------

/// One borrowed window target. DXGI allows exactly one chain per HWND, so
/// duplicate registrations reuse the existing record.
struct CtRenderDeviceD3D11::DxSurface {
    CtRhiSurfaceId id = kNoSurfaceId;
    HWND hwnd = nullptr;
    ComPtr<IDXGISwapChain1> chain;
    ComPtr<ID3D11Texture2D> backBuffer;
    int swapW = 0;
    int swapH = 0;
};

struct CtRenderDeviceD3D11::Impl {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Buffer> streamVb;      ///< internal streaming vertex buffer

    ComPtr<ID3D11Buffer> viewportCb;    ///< c0: (w, h, 0, 0) for pixel->NDC
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11VertexShader> solidVs;
    ComPtr<ID3D11PixelShader> solidPs;
    ComPtr<ID3D11VertexShader> glyphVs;
    ComPtr<ID3D11PixelShader> glyphPs;

    /// RHI3: the window surface. `hwnd` is borrowed from UI3's
    /// CtPlatformWindow; the swap chain is owned here.
    HWND hwnd = nullptr;
    ComPtr<IDXGISwapChain1> swapChain;
    ComPtr<ID3D11Texture2D> backBuffer; ///< the CURRENT swap-chain image
    int swapW = 0;
    int swapH = 0;

    // --- RHI6 multi-target state -----------------------------------------
    std::vector<DxSurface> surfaces;
    CtRhiSurfaceId activeRealId = kNoSurfaceId;
    CtRhiSurfaceId primaryRealId = kNoSurfaceId;
    CtRhiSurfaceId nextRealId = 1;
    std::uint64_t uploadCount = 0;

    /// The swap interval requested at create() (CtRhiDeviceDesc::swapInterval,
    /// default 1 = vsync). Forwarded to Present.
    UINT swapInterval = 1u;

    /// The damage rect handed to blit(), kept for API compatibility. On the
    /// DISCARD chain the whole target is copied (section 5.0), so it is not
    /// forwarded to Present.
    CtRhiRect presentDirty{};
    bool presentDirtyValid = false;

    CtRhiSize size{};
    ID3D11Texture2D* currentTarget = nullptr; ///< NOT owned (the caller's)
    bool inFrame = false;
    /// The staging texture used by readRenderTarget (kept for reuse).
    /// Readback support: a CPU-visible staging copy plus its pixel store.
    mutable ComPtr<ID3D11Texture2D> readback;
    mutable std::vector<std::uint8_t> readbackPixels;
    /// The color target size of the CURRENT frame (from beginFrame). blit
    /// checks it against the swap chain size before CopyResource (mismatched
    /// dimensions fail, audit WARN-1 rev.1).
    int targetW = 0;
    int targetH = 0;
    /// RHI7: format of the current/last color target. All storage stays
    /// R8G8B8A8_UNORM; only the explicit encode step and the readback tag
    /// depend on it (docs/ui/15 D5).
    CtRhiPixelFormat targetFormat = CtRhiPixelFormat::kRgba8Unorm;
    /// Format the reusable staging texture was created for.
    CtRhiPixelFormat readbackFormat = CtRhiPixelFormat::kRgba8Unorm;
    /// The target of the LAST frame: readRenderTarget copies from it
    /// (beginFrame/endFrame only borrow the caller's texture).
    ID3D11Texture2D* lastTarget = nullptr; ///< NOT owned
};

CtRenderDeviceD3D11::CtRenderDeviceD3D11(Impl* impl) noexcept : m_impl(impl) {}

CtRenderDeviceD3D11::~CtRenderDeviceD3D11() { delete m_impl; }

std::uint64_t CtRenderDeviceD3D11::uploadVerticesCallCountForTest() const noexcept {
    return m_impl ? m_impl->uploadCount : 0u;
}

std::size_t CtRenderDeviceD3D11::registeredSurfaceCountForTest() const noexcept {
    return m_impl ? m_impl->surfaces.size() : 0u;
}

CtRhiPixelFormat CtRenderDeviceD3D11::capturedFormatForTest() const noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiPixelFormat::kRgba8Unorm;
    return m_impl ? m_impl->targetFormat : CtRhiPixelFormat::kRgba8Unorm;
}

std::unique_ptr<CtRenderDeviceD3D11> CtRenderDeviceD3D11::create(
    const CtRhiDeviceDesc& desc, CtRhiError& err) noexcept {
    err = CtRhiError::kOk;
    if (desc.surfaceSize.width <= 0 || desc.surfaceSize.height <= 0) {
        err = CtRhiError::kTargetSizeInvalid;
        return nullptr;
    }

    auto impl = std::unique_ptr<Impl>(new (std::nothrow) Impl());
    if (!impl) {
        err = CtRhiError::kOutOfDeviceMemory;
        return nullptr;
    }
    try {
        impl->surfaces.reserve(kMaxRhiSurfaces); // no allocation on register
    } catch (...) {
        err = CtRhiError::kOutOfDeviceMemory;
        return nullptr;
    }

    D3D_FEATURE_LEVEL got = D3D_FEATURE_LEVEL_11_0;
    const D3D_FEATURE_LEVEL want[] = {D3D_FEATURE_LEVEL_11_0,
                                      D3D_FEATURE_LEVEL_10_1,
                                      D3D_FEATURE_LEVEL_10_0};
    const UINT flags = desc.enableDebugLayer ? D3D11_CREATE_DEVICE_DEBUG : 0;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                   flags, want, 3, D3D11_SDK_VERSION,
                                   impl->device.put(), &got, impl->ctx.put());
    if (FAILED(hr)) {
        // Fall back to WARP so the backend still works on machines without a
        // discrete GPU (and in CI).
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, want, 3,
                               D3D11_SDK_VERSION, impl->device.put(), &got,
                               impl->ctx.put());
    }
    if (FAILED(hr) || !impl->device) {
        err = CtRhiError::kDeviceCreationFailed;
        return nullptr;
    }

    impl->size = desc.surfaceSize;
    impl->swapInterval =
        desc.swapInterval > 0 ? static_cast<UINT>(desc.swapInterval) : 0u;

    // Streaming vertex buffer: one, internal, never exposed (section 4.6).
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = static_cast<UINT>(kMaxVertexBufferBytes);
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(impl->device->CreateBuffer(&bd, nullptr, impl->streamVb.put()))) {
        err = CtRhiError::kOutOfDeviceMemory;
        return nullptr;
    }

    // Viewport constant buffer (pixel -> NDC, section 5.4).
    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth = 16; // one float4
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(impl->device->CreateBuffer(&cbd, nullptr, impl->viewportCb.put()))) {
        err = CtRhiError::kOutOfDeviceMemory;
        return nullptr;
    }

    // Scissor on (the damage rect), culling off (quads are wound either way).
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.ScissorEnable = TRUE;
    rd.DepthClipEnable = TRUE;
    if (FAILED(impl->device->CreateRasterizerState(
            &rd, impl->raster.put()))) {
        err = CtRhiError::kDeviceCreationFailed;
        return nullptr;
    }

    // Premultiplied alpha: src * 1 + dst * (1 - src.a).
    D3D11_BLEND_DESC bl{};
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(impl->device->CreateBlendState(&bl, impl->blend.put()))) {
        err = CtRhiError::kDeviceCreationFailed;
        return nullptr;
    }

    // NEAREST sampling (section 5.4): pixel-exact, no filtering surprises.
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(impl->device->CreateSamplerState(&sd, impl->sampler.put()))) {
        err = CtRhiError::kDeviceCreationFailed;
        return nullptr;
    }

    // Compile the two built-in shaders (section 9A).
    ComPtr<ID3DBlob> vsBlob;
    ComPtr<ID3DBlob> psBlob;
    if (!compile(kSolidShader, "vsMain", "vs_4_0", vsBlob) ||
        !compile(kSolidShader, "psMain", "ps_4_0", psBlob)) {
        err = CtRhiError::kDeviceCreationFailed;
        return nullptr;
    }
    if (FAILED(impl->device->CreateVertexShader(
            vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr,
            impl->solidVs.put())) ||
        FAILED(impl->device->CreatePixelShader(
            psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr,
            impl->solidPs.put()))) {
        err = CtRhiError::kDeviceCreationFailed;
        return nullptr;
    }

    if (!compile(kGlyphShader, "vsMain", "vs_4_0", vsBlob) ||
        !compile(kGlyphShader, "psMain", "ps_4_0", psBlob)) {
        err = CtRhiError::kDeviceCreationFailed;
        return nullptr;
    }
    if (FAILED(impl->device->CreateVertexShader(
            vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr,
            impl->glyphVs.put())) ||
        FAILED(impl->device->CreatePixelShader(
            psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr,
            impl->glyphPs.put()))) {
        err = CtRhiError::kDeviceCreationFailed;
        return nullptr;
    }

    auto* created = new (std::nothrow) CtRenderDeviceD3D11(impl.get());
    if (created == nullptr) {
        err = CtRhiError::kOutOfDeviceMemory;
        return nullptr;
    }
    impl.release();
    return std::unique_ptr<CtRenderDeviceD3D11>(created);
}

bool CtRenderDeviceD3D11::supports(CtRhiFeature f) const noexcept {
    if (f == CtRhiFeature::kNone)
        return true;
    // Readback yes (RHI2's whole point); MSAA no (v1).
    return !hasFeature(f, CtRhiFeature::kMsaa);
}

CtRhiError CtRenderDeviceD3D11::registerSurface(const CtRhiSurfaceHandle& h,
                                                CtRhiSurfaceId& outId) noexcept {
    outId = kNoSurfaceId;
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    auto* hwnd = static_cast<HWND>(h.native);
    if (hwnd == nullptr || !IsWindow(hwnd))
        return CtRhiError::kSurfaceNotAttached;
    for (const DxSurface& s : m_impl->surfaces) {
        if (s.hwnd == hwnd) {
            outId = s.id;
            return CtRhiError::kOk;
        }
    }
    if (m_impl->surfaces.size() >= kMaxRhiSurfaces)
        return CtRhiError::kResourceLimit;

    DxSurface surface;
    const CtRhiError err = createSurfaceChain(hwnd, surface);
    if (err != CtRhiError::kOk)
        return err;
    if (m_impl->nextRealId >= kNoSurfaceId)
        return CtRhiError::kResourceLimit;
    surface.id = m_impl->nextRealId++;
    const CtRhiSurfaceId id = surface.id;
    m_impl->surfaces.push_back(std::move(surface));
    if (m_impl->primaryRealId == kNoSurfaceId)
        m_impl->primaryRealId = id;
    outId = id;
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceD3D11::selectSurface(CtRhiSurfaceId id) noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    if (id != kNoSurfaceId) {
        const CtRhiSurfaceId realId = resolveSurfaceId(*m_impl, id);
        DxSurface* surface = findSurface(*m_impl, realId);
        if (surface == nullptr)
            return CtRhiError::kSurfaceNotAttached;
        syncActiveMirror(*m_impl, surface);
        m_impl->activeRealId = realId;
    } else {
        syncActiveMirror(*m_impl, nullptr);
        m_impl->activeRealId = kNoSurfaceId;
    }
    return CtRhiError::kOk;
}

CtRhiSurfaceId CtRenderDeviceD3D11::activeSurface() const noexcept {
    if (m_impl == nullptr || m_impl->activeRealId == kNoSurfaceId)
        return kNoSurfaceId;
    if (m_impl->activeRealId == m_impl->primaryRealId)
        return kPrimarySurfaceId;
    return m_impl->activeRealId;
}

CtRhiError CtRenderDeviceD3D11::unregisterSurface(CtRhiSurfaceId id) noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    const CtRhiSurfaceId realId = resolveSurfaceId(*m_impl, id);
    if (realId == kNoSurfaceId || findSurface(*m_impl, realId) == nullptr)
        return CtRhiError::kSurfaceNotAttached;
    if (m_impl->activeRealId == realId)
        (void)selectSurface(kNoSurfaceId);
    auto& surfaces = m_impl->surfaces;
    for (auto it = surfaces.begin(); it != surfaces.end(); ++it) {
        if (it->id == realId) {
            surfaces.erase(it);
            break;
        }
    }
    if (m_impl->primaryRealId == realId)
        m_impl->primaryRealId = kNoSurfaceId;
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceD3D11::attachSurface(
    const CtRhiSurfaceHandle& h) noexcept {
    const CtRhiSurfaceId oldPrimary = m_impl->primaryRealId;
    const std::size_t countBefore = m_impl->surfaces.size();
    CtRhiSurfaceId id = kNoSurfaceId;
    CtRhiError err = registerSurface(h, id);
    if (err != CtRhiError::kOk)
        return err;
    err = selectSurface(id);
    if (err != CtRhiError::kOk) {
        if (m_impl->surfaces.size() > countBefore)
            (void)unregisterSurface(id);
        return err;
    }
    m_impl->primaryRealId = id;
    if (oldPrimary != kNoSurfaceId && oldPrimary != id)
        (void)unregisterSurface(oldPrimary);
    return CtRhiError::kOk;
}

/// Fill `swapDesc` from the CURRENT client area of the attached window.
/// Returns false (and leaves `w`/`h` untouched) when the rect is unusable.
static bool swapChainSize(HWND hwnd, int& w, int& h) noexcept {
    if (!hwnd)
        return false;
    RECT rc{};
    if (!GetClientRect(hwnd, &rc))
        return false;
    w = rc.right - rc.left;
    h = rc.bottom - rc.top;
    return w > 0 && h > 0;
}

/// Resolve the DXGI factory that created the adapter of the device.
static bool getDxgiFactory(ID3D11Device* device,
                           ComPtr<IDXGIFactory2>& factory) noexcept {
    ComPtr<IDXGIDevice> dxgiDevice;
    if (FAILED(device->QueryInterface(__uuidof(IDXGIDevice),
                                      reinterpret_cast<void**>(
                                          dxgiDevice.put()))))
        return false;
    ComPtr<IDXGIAdapter> adapter;
    if (FAILED(dxgiDevice->GetAdapter(adapter.put())))
        return false;
    return SUCCEEDED(adapter->GetParent(
        __uuidof(IDXGIFactory2), reinterpret_cast<void**>(factory.put())));
}

CtRhiSurfaceId CtRenderDeviceD3D11::resolveSurfaceId(
    const Impl& impl, CtRhiSurfaceId id) const noexcept {
    if (id == kPrimarySurfaceId)
        return impl.primaryRealId;
    if (id == kNoSurfaceId)
        return kNoSurfaceId;
    return id;
}

CtRenderDeviceD3D11::DxSurface* CtRenderDeviceD3D11::findSurface(
    Impl& impl, CtRhiSurfaceId realId) noexcept {
    if (realId == kNoSurfaceId)
        return nullptr;
    for (DxSurface& s : impl.surfaces)
        if (s.id == realId)
            return &s;
    return nullptr;
}

void CtRenderDeviceD3D11::syncActiveMirror(Impl& impl, DxSurface* surface) noexcept {
    if (surface == nullptr) {
        impl.hwnd = nullptr;
        impl.swapChain.reset();
        impl.backBuffer.reset();
        impl.swapW = 0;
        impl.swapH = 0;
        impl.size = CtRhiSize{};
        return;
    }
    impl.hwnd = surface->hwnd;
    impl.swapChain = retainComPtr(surface->chain.get());
    impl.backBuffer = retainComPtr(surface->backBuffer.get());
    impl.swapW = surface->swapW;
    impl.swapH = surface->swapH;
    impl.size = CtRhiSize{surface->swapW, surface->swapH};
}

CtRhiError CtRenderDeviceD3D11::createSurfaceChain(HWND hwnd,
                                                   DxSurface& out) noexcept {
    int w = 0;
    int h = 0;
    if (!swapChainSize(hwnd, w, h))
        return CtRhiError::kTargetSizeInvalid;
    ComPtr<IDXGIFactory2> factory;
    if (!getDxgiFactory(m_impl->device.get(), factory))
        return CtRhiError::kDeviceCreationFailed;

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = static_cast<UINT>(w);
    desc.Height = static_cast<UINT>(h);
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    desc.Scaling = DXGI_SCALING_STRETCH;

    ComPtr<IDXGISwapChain1> fresh;
    if (FAILED(factory->CreateSwapChainForHwnd(
            m_impl->device.get(), hwnd, &desc, nullptr, nullptr, fresh.put())))
        return CtRhiError::kSwapChainFailure;
    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

    ComPtr<ID3D11Texture2D> image;
    if (FAILED(fresh->GetBuffer(0, __uuidof(ID3D11Texture2D),
                                reinterpret_cast<void**>(image.put()))))
        return CtRhiError::kSwapChainFailure;

    out.hwnd = hwnd;
    out.chain = std::move(fresh);
    out.backBuffer = std::move(image);
    out.swapW = w;
    out.swapH = h;
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceD3D11::recreateSwapChain() noexcept {
    if (!m_impl->hwnd)
        return CtRhiError::kSurfaceNotAttached;

    // The back buffer must match the client area, not the requested size:
    // the OS may have adjusted the window.
    // Failure paths leave all bound state untouched: the PREVIOUS chain (and
    // its size) stays authoritative. m_impl->size deliberately keeps the old
    // value - it describes the chain that is still bound, so readback/blit
    // remain consistent with the surviving chain.
    int w = 0;
    int h = 0;
    if (!swapChainSize(m_impl->hwnd, w, h))
        return CtRhiError::kTargetSizeInvalid;

    ComPtr<IDXGIFactory2> factory;
    if (!getDxgiFactory(m_impl->device.get(), factory))
        return CtRhiError::kDeviceCreationFailed;

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = static_cast<UINT>(w);
    desc.Height = static_cast<UINT>(h);
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    // DISCARD (bitblt model) with 2 buffers: the most broadly compatible
    // swap effect for D3D11. FLIP_SEQUENTIAL was tried first (the modern
    // path), but Present1 crashes inside dxgi.dll on this machine (Intel
    // Iris Xe, 32-bit MinGW, interactive session) whenever the present is
    // actually executed - dirty-rect variants return INVALID_CALL (MSDN:
    // dirty rects are bitblt-only) and clean Present1 calls crash the
    // driver path. DISCARD accepts any SyncInterval without ALLOW_TEARING,
    // keeps the back buffer across Present (the persistent color target +
    // whole-target blit of section 5.0 remains correct and conservative),
    // and present uses the classic IDXGISwapChain::Present.
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    desc.Scaling = DXGI_SCALING_STRETCH;
    // No ALLOW_TEARING needed on a DISCARD chain: any SyncInterval works.

    // Build the NEW chain BEFORE releasing the old one. If creation fails
    // the previous chain (and its image) survives, so a bound window never
    // ends up with a missing swap chain (audit MUST-2, rev.1).
    ComPtr<IDXGISwapChain1> fresh;
    if (FAILED(factory->CreateSwapChainForHwnd(
            m_impl->device.get(), m_impl->hwnd, &desc, nullptr, nullptr,
            fresh.put())))
        return CtRhiError::kSwapChainFailure;

    // Never let DXGI intercept Alt+Enter: the window is owned by UI3.
    // Best-effort: association is advisory and its failure is non-fatal.
    factory->MakeWindowAssociation(m_impl->hwnd, DXGI_MWA_NO_ALT_ENTER);

    ComPtr<ID3D11Texture2D> image;
    if (FAILED(fresh->GetBuffer(0, __uuidof(ID3D11Texture2D),
                                reinterpret_cast<void**>(image.put()))))
        return CtRhiError::kSwapChainFailure;

    // Everything succeeded: swap the new chain in. The old image is dropped
    // with the old chain (ComPtr::reset on assignment).
    m_impl->swapChain = std::move(fresh);
    m_impl->backBuffer = std::move(image);
    m_impl->swapW = w;
    m_impl->swapH = h;
    m_impl->size = CtRhiSize{w, h};
    m_impl->readback.reset(); // recreate lazily at the new size
    return CtRhiError::kOk;
}

void CtRenderDeviceD3D11::detachSurface() noexcept {
    if (!m_affinity.assertSameThread())
        return; // void contract: fail silently off-thread
    const CtRhiSurfaceId primary = resolveSurfaceId(*m_impl, kPrimarySurfaceId);
    (void)selectSurface(kNoSurfaceId);
    if (primary != kNoSurfaceId)
        (void)unregisterSurface(primary);
}

CtRhiError CtRenderDeviceD3D11::resizeTarget(int w, int h) noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    if (w <= 0 || h <= 0)
        return CtRhiError::kTargetSizeInvalid;

    if (m_impl->swapChain) {
        // With a window attached the chain decides the size: ResizeBuffers
        // keeps the SAME chain object alive. A rebuild (CreateSwapChainFor
        // Hwnd) must NOT be attempted here - DXGI allows exactly one chain
        // per window, so the old chain would have to be released first,
        // which is exactly the "bound window loses its chain" hazard the
        // build-then-release ordering in recreateSwapChain exists to prevent.
        // The caller's w/h are advisory; the real client area is read from
        // the window.
        int cw = 0;
        int ch = 0;
        if (!swapChainSize(m_impl->hwnd, cw, ch))
            return CtRhiError::kTargetSizeInvalid;
        const HRESULT hr = m_impl->swapChain->ResizeBuffers(
            2, static_cast<UINT>(cw), static_cast<UINT>(ch),
            DXGI_FORMAT_R8G8B8A8_UNORM, 0);
        if (FAILED(hr))
            return CtRhiError::kSwapChainFailure;
        m_impl->swapW = cw;
        m_impl->swapH = ch;
        if (DxSurface* s = findSurface(*m_impl, m_impl->activeRealId)) {
            s->swapW = cw;
            s->swapH = ch;
            s->backBuffer.reset();
        }
        m_impl->backBuffer.reset(); // re-acquired on the next blit
        m_impl->readback.reset();   // recreate lazily at the new size
        // With a window attached the REAL client area is the source of
        // truth (the caller's w/h are advisory - a DPI-virtualized window
        // may not match). Record it so readback/blit state is self-consistent.
        m_impl->size = CtRhiSize{cw, ch};
    } else {
        m_impl->size = CtRhiSize{w, h};
        m_impl->readback.reset(); // recreate lazily at the new size
    }
    // The caller is about to hand us a NEW color target: the previous frame's
    // borrow must not survive, or the next blit/readback could use a stale
    // image (audit WARN-1, rev.1).
    m_impl->currentTarget = nullptr;
    m_impl->lastTarget = nullptr;
    m_impl->inFrame = false;
    return CtRhiError::kOk;
}

std::unique_ptr<CtRhiTexture> CtRenderDeviceD3D11::createTexture(
    const CtRhiTextureDesc& d, CtRhiError& err) noexcept {
    err = CtRhiError::kOk;
    if (!m_affinity.assertSameThread()) {
        err = CtRhiError::kNotInitialized;
        return nullptr;
    }
    if (d.width <= 0 || d.height <= 0) {
        err = CtRhiError::kTargetSizeInvalid;
        return nullptr;
    }
    // RHI7: unknown formats must fail before any D3D resource is created.
    if (d.format != CtRhiPixelFormat::kRgba8Unorm &&
        d.format != CtRhiPixelFormat::kR8Unorm &&
        d.format != CtRhiPixelFormat::kRgba8UnormSrgb) {
        err = CtRhiError::kUnsupportedFormat;
        return nullptr;
    }
    const bool r8 = d.format == CtRhiPixelFormat::kR8Unorm;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = static_cast<UINT>(d.width);
    td.Height = static_cast<UINT>(d.height);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = r8 ? DXGI_FORMAT_R8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    // RHI7/D5: an sRGB target is write-only; do not advertise an SRV binding.
    td.BindFlags = 0u;
    if (d.format != CtRhiPixelFormat::kRgba8UnormSrgb)
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (d.renderTarget)
        td.BindFlags |= D3D11_BIND_RENDER_TARGET;

    ComPtr<ID3D11Texture2D> tex;
    if (FAILED(m_impl->device->CreateTexture2D(&td, nullptr, tex.put()))) {
        err = CtRhiError::kOutOfDeviceMemory;
        return nullptr;
    }

    ComPtr<ID3D11ShaderResourceView> srv;
    // RHI7/D5: an sRGB target is write-only; no sRGB SRV is created.
    if (d.format != CtRhiPixelFormat::kRgba8UnormSrgb &&
        FAILED(m_impl->device->CreateShaderResourceView(tex.get(), nullptr,
                                                        srv.put()))) {
        err = CtRhiError::kDeviceCreationFailed;
        return nullptr;
    }
    ComPtr<ID3D11RenderTargetView> rtv;
    if (d.renderTarget &&
        FAILED(m_impl->device->CreateRenderTargetView(tex.get(), nullptr,
                                                      rtv.put()))) {
        err = CtRhiError::kDeviceCreationFailed;
        return nullptr;
    }

    auto out = std::unique_ptr<CtRhiTexture>(
        new (std::nothrow) CtD3D11Texture(d, std::move(tex), std::move(srv),
                                          std::move(rtv)));
    if (!out)
        err = CtRhiError::kOutOfDeviceMemory;
    return out;
}

std::unique_ptr<CtRhiBuffer> CtRenderDeviceD3D11::createBuffer(
    const CtRhiBufferDesc& d, CtRhiError& err) noexcept {
    err = CtRhiError::kOk;
    if (!m_affinity.assertSameThread()) {
        err = CtRhiError::kNotInitialized;
        return nullptr;
    }
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = static_cast<UINT>(d.sizeBytes);
    bd.Usage = d.dynamic ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    if (d.dynamic)
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ComPtr<ID3D11Buffer> buf;
    if (FAILED(m_impl->device->CreateBuffer(&bd, nullptr, buf.put()))) {
        err = CtRhiError::kOutOfDeviceMemory;
        return nullptr;
    }
    auto out = std::unique_ptr<CtRhiBuffer>(
        new (std::nothrow) CtD3D11Buffer(d, std::move(buf)));
    if (!out)
        err = CtRhiError::kOutOfDeviceMemory;
    return out;
}

std::unique_ptr<CtRhiPipeline> CtRenderDeviceD3D11::createPipeline(
    const CtRhiPipelineDesc& d, CtRhiError& err) noexcept {
    err = CtRhiError::kOk;
    if (!m_affinity.assertSameThread()) {
        err = CtRhiError::kNotInitialized;
        return nullptr;
    }
    if (!pipelineFormatValid(d)) {
        err = CtRhiError::kUnsupportedFormat;
        return nullptr;
    }

    const D3D11_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0,
         D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8,
         D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 16,
         D3D11_INPUT_PER_VERTEX_DATA, 0},
    };

    ComPtr<ID3DBlob> vsBlob;
    const char* src = d.sampleTexture ? kGlyphShader : kSolidShader;
    if (!compile(src, "vsMain", "vs_4_0", vsBlob)) {
        err = CtRhiError::kDeviceCreationFailed;
        return nullptr;
    }
    ComPtr<ID3D11InputLayout> il;
    if (FAILED(m_impl->device->CreateInputLayout(
            layout, 3, vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(),
            il.put()))) {
        err = CtRhiError::kDeviceCreationFailed;
        return nullptr;
    }

    // Reuse the shaders compiled at creation (same source). retainComPtr()
    // AddRefs them so the pipeline owns an independent reference.
    auto vs = retainComPtr(d.sampleTexture ? m_impl->glyphVs.get()
                                           : m_impl->solidVs.get());
    auto ps = retainComPtr(d.sampleTexture ? m_impl->glyphPs.get()
                                           : m_impl->solidPs.get());

    auto out = std::unique_ptr<CtRhiPipeline>(
        new (std::nothrow) CtD3D11Pipeline(d, std::move(vs), std::move(ps),
                                           std::move(il), d.sampleTexture));
    if (!out)
        err = CtRhiError::kOutOfDeviceMemory;
    return out;
}

CtRhiError CtRenderDeviceD3D11::beginFrame(CtRhiTexture* colorTarget) noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    if (!m_impl->device || m_impl->inFrame)
        return CtRhiError::kResourceLimit;
    auto* tex = dynamic_cast<CtD3D11Texture*>(colorTarget);
    if (!tex || !tex->rtv())
        return CtRhiError::kResourceLimit;

    m_impl->currentTarget = tex->texture();
    m_impl->lastTarget = tex->texture(); // readback after endFrame
    m_impl->targetW = tex->desc().width;
    m_impl->targetH = tex->desc().height;
    m_impl->targetFormat = tex->desc().format;
    m_impl->inFrame = true;

    // Bind the persistent target and DO NOT clear: the whole point of the
    // persistent target is that a damage-only repaint preserves the rest
    // (sections 5.0 / 4A.3).
    ID3D11RenderTargetView* rtv = tex->rtv();
    m_impl->ctx->OMSetRenderTargets(1, &rtv, nullptr);

    const D3D11_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(tex->desc().width),
                            static_cast<float>(tex->desc().height), 0.0f,
                            1.0f};
    m_impl->ctx->RSSetViewports(1, &vp);
    m_impl->ctx->RSSetState(m_impl->raster.get());
    const float blendFactor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    m_impl->ctx->OMSetBlendState(m_impl->blend.get(), blendFactor,
                                 0xFFFFFFFF);
    ID3D11SamplerState* smp = m_impl->sampler.get();
    m_impl->ctx->PSSetSamplers(0, 1, &smp);

    // Upload the viewport size for the pixel -> NDC transform.
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (SUCCEEDED(m_impl->ctx->Map(m_impl->viewportCb.get(), 0,
                                   D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        auto* cb = static_cast<float*>(mapped.pData);
        cb[0] = static_cast<float>(tex->desc().width);
        cb[1] = static_cast<float>(tex->desc().height);
        cb[2] = 0.0f;
        cb[3] = 0.0f;
        m_impl->ctx->Unmap(m_impl->viewportCb.get(), 0);
    }
    ID3D11Buffer* cbs[1] = {m_impl->viewportCb.get()};
    m_impl->ctx->VSSetConstantBuffers(0, 1, cbs);
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceD3D11::uploadVertices(const CtRhiVertex* verts,
                                               std::uint32_t count) noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    if (!verts || count == 0 || count > kMaxVertices)
        return CtRhiError::kResourceLimit;
    if (!m_impl->inFrame)
        return CtRhiError::kNotInitialized;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    // DISCARD: the driver may rename the buffer, so repeated per-segment
    // uploads in one frame do not stall (section 5.2).
    if (FAILED(m_impl->ctx->Map(m_impl->streamVb.get(), 0, D3D11_MAP_WRITE_DISCARD,
                                0, &mapped)))
        return CtRhiError::kOutOfDeviceMemory;
    // RHI7/D5: encode in the mapped buffer (zero heap allocation). The target
    // storage stays UNORM, so the driver performs no hidden conversion.
    auto* dst = static_cast<CtRhiVertex*>(mapped.pData);
    std::memcpy(dst, verts,
                static_cast<std::size_t>(count) * sizeof(CtRhiVertex));
    if (m_impl->targetFormat == CtRhiPixelFormat::kRgba8UnormSrgb) {
        for (std::uint32_t i = 0; i < count; ++i)
            dst[i].rgba = encodePremultiplied(dst[i].rgba);
    }
    m_impl->ctx->Unmap(m_impl->streamVb.get(), 0);

    const UINT stride = sizeof(CtRhiVertex);
    const UINT offset = 0;
    ID3D11Buffer* vb = m_impl->streamVb.get();
    m_impl->ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
    m_impl->ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ++m_impl->uploadCount;
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceD3D11::uploadTexture(CtRhiTexture& tex,
                                              const CtRhiRect& region,
                                              const void* pixels,
                                              std::size_t bytesPerRow) noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    auto* t = dynamic_cast<CtD3D11Texture*>(&tex);
    if (!t || !pixels)
        return CtRhiError::kUnsupportedFormat;
    const int texW = t->desc().width;
    const int texH = t->desc().height;
    if (region.x < 0 || region.y < 0 || region.width <= 0 ||
        region.height <= 0 || region.x > texW || region.y > texH ||
        region.width > texW - region.x || region.height > texH - region.y)
        return CtRhiError::kResourceLimit;

    const UINT bpp = t->desc().format == CtRhiPixelFormat::kR8Unorm ? 1u : 4u;
    // UpdateSubresource addresses the region in TEXELS; the caller's buffer
    // is described by bytesPerRow.
    const D3D11_BOX box{static_cast<UINT>(region.x),
                        static_cast<UINT>(region.y), 0u,
                        static_cast<UINT>(region.x + region.width),
                        static_cast<UINT>(region.y + region.height), 1u};
    const auto* src = static_cast<const std::uint8_t*>(pixels);
    if (bytesPerRow == static_cast<std::size_t>(region.width) * bpp) {
        // Tightly packed: one call, no staging copy.
        m_impl->ctx->UpdateSubresource(t->texture(), 0, &box, src,
                                       static_cast<UINT>(bytesPerRow), 0);
        return CtRhiError::kOk;
    }
    // Padded rows (the atlas stages rows at kMaxGlyphExtent): repack.
    std::unique_ptr<std::uint8_t[]> tight(
        new (std::nothrow) std::uint8_t[static_cast<std::size_t>(region.width) *
                                        static_cast<std::size_t>(region.height) *
                                        bpp]);
    if (!tight)
        return CtRhiError::kOutOfDeviceMemory;
    for (int row = 0; row < region.height; ++row) {
        std::memcpy(tight.get() + static_cast<std::size_t>(row) *
                                      static_cast<std::size_t>(region.width) * bpp,
                    src + static_cast<std::size_t>(row) * bytesPerRow,
                    static_cast<std::size_t>(region.width) * bpp);
    }
    m_impl->ctx->UpdateSubresource(
        t->texture(), 0, &box, tight.get(),
        static_cast<UINT>(region.width) * bpp, 0);
    return CtRhiError::kOk;
}

void CtRenderDeviceD3D11::draw(const CtRhiDrawCmd* cmds,
                               std::size_t count) noexcept {
    if (!m_affinity.assertSameThread())
        return; // void contract: fail silently off-thread
    if (!cmds || !m_impl->inFrame)
        return;
    for (std::size_t i = 0; i < count; ++i) {
        const CtRhiDrawCmd& cmd = cmds[i];
        auto* pipe = dynamic_cast<CtD3D11Pipeline*>(cmd.pipeline);
        if (!pipe)
            continue;

        const LONG l = cmd.scissor.x;
        const LONG t = cmd.scissor.y;
        const LONG r = cmd.scissor.x + cmd.scissor.width;
        const LONG b = cmd.scissor.y + cmd.scissor.height;
        if (r <= l || b <= t)
            continue;
        const D3D11_RECT rect{l, t, r, b};
        m_impl->ctx->RSSetScissorRects(1, &rect);

        m_impl->ctx->IASetInputLayout(pipe->layout());
        m_impl->ctx->VSSetShader(pipe->vs(), nullptr, 0);
        m_impl->ctx->PSSetShader(pipe->ps(), nullptr, 0);

        if (pipe->textured()) {
            auto* tex =
                dynamic_cast<const CtD3D11Texture*>(cmd.texture);
            if (!tex)
                continue;
            ID3D11ShaderResourceView* srv = tex->srv();
            m_impl->ctx->PSSetShaderResources(0, 1, &srv);
        } else {
            ID3D11ShaderResourceView* none = nullptr;
            m_impl->ctx->PSSetShaderResources(0, 1, &none);
        }

        m_impl->ctx->Draw(cmd.vertexCount, cmd.firstVertex);
    }
}

CtRhiError CtRenderDeviceD3D11::endFrame() noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    if (!m_impl->inFrame)
        return CtRhiError::kNotInitialized;
    m_impl->inFrame = false;
    m_impl->currentTarget = nullptr;
    ID3D11RenderTargetView* none = nullptr;
    m_impl->ctx->OMSetRenderTargets(1, &none, nullptr);
    // Force the commands to be submitted before a possible readback.
    m_impl->ctx->Flush();
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceD3D11::blitColorTargetToBackbuffer(
    const CtRhiRect& dirtyHint) noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    m_impl->presentDirty = dirtyHint;
    m_impl->presentDirtyValid =
        dirtyHint.width > 0 && dirtyHint.height > 0;

    if (!m_impl->hwnd)
        return CtRhiError::kOk; // off-screen only: the target IS the image

    if (!m_impl->swapChain)
        return CtRhiError::kSwapChainFailure; // bound but chain missing
    if (!m_impl->backBuffer) {
        // A swap chain hands out a NEW back buffer after every Present
        // (DISCARD chains rotate internal buffers too).
        if (FAILED(m_impl->swapChain->GetBuffer(
                0, __uuidof(ID3D11Texture2D),
                reinterpret_cast<void**>(m_impl->backBuffer.put()))))
            return CtRhiError::kSwapChainFailure;
        if (DxSurface* s = findSurface(*m_impl, m_impl->activeRealId))
            s->backBuffer = retainComPtr(m_impl->backBuffer.get());
    }

    // The persistent target is the only copy source. It must match the swap
    // chain size: CopyResource between mismatched dimensions fails (audit
    // WARN-1 rev.1). kTargetSizeInvalid (not kSwapChainFailure): the chain
    // exists and presents fine - the CALLER handed a target of the wrong size.
    if (m_impl->targetW != m_impl->swapW || m_impl->targetH != m_impl->swapH)
        return CtRhiError::kTargetSizeInvalid;

    // WHOLE-TARGET copy (section 5.0). A flip chain does not preserve the
    // back buffer across Present, so copying only the damage rect would
    // leave undefined pixels on screen. The dirtyHint is a compositor hint,
    // not a copy bound.
    ID3D11Texture2D* src = m_impl->lastTarget ? m_impl->lastTarget
                                              : m_impl->currentTarget;
    if (!src)
        return CtRhiError::kResourceLimit;

    m_impl->ctx->CopyResource(m_impl->backBuffer.get(), src);
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceD3D11::present() noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    if (!m_impl->hwnd)
        return CtRhiError::kOk; // off-screen: nothing to present
    if (!m_impl->swapChain)
        return CtRhiError::kSwapChainFailure; // bound but chain missing

    // The stored swapInterval is forwarded. On a DISCARD (bitblt-model)
    // chain any SyncInterval is legal without ALLOW_TEARING (see
    // recreateSwapChain). The dirty-rect hint is intentionally not passed:
    // the blit copied the whole target (section 5.0), so the full frame is
    // presented; presentDirtyValid is kept for API compatibility only.
    const HRESULT hr = m_impl->swapChain->Present(m_impl->swapInterval, 0);

    if (FAILED(hr)) {
        // All present failures funnel into kSwapChainFailure - the UI
        // degradation path (doc section 5.5). DXGI_ERROR_DEVICE_REMOVED /
        // DEVICE_RESET are NOT re-classified: the device is gone either way
        // and the caller must recreate it; distinguishing the codes here
        // would only paper over the loss. Drop the chain so a subsequent
        // present() reports the failure once instead of spamming it.
        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
            m_impl->swapChain.reset();
        return CtRhiError::kSwapChainFailure;
    }
    // The next Present gets a fresh back buffer.
    if (DxSurface* s = findSurface(*m_impl, m_impl->activeRealId))
        s->backBuffer.reset();
    m_impl->backBuffer.reset();
    m_impl->presentDirtyValid = false;
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceD3D11::readRenderTarget(CtRhiReadback& out) noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    if (!m_impl->lastTarget || m_impl->targetW <= 0 || m_impl->targetH <= 0)
        return CtRhiError::kReadbackUnsupported;
    const int rw = m_impl->targetW;
    const int rh = m_impl->targetH;

    // The staging texture must match the color target, NOT the active surface.
    if (m_impl->readback) {
        D3D11_TEXTURE2D_DESC existing{};
        m_impl->readback->GetDesc(&existing);
        if (existing.Width != static_cast<UINT>(rw) ||
            existing.Height != static_cast<UINT>(rh) ||
            m_impl->readbackFormat != m_impl->targetFormat)
            m_impl->readback.reset();
    }
    if (!m_impl->readback) {
        D3D11_TEXTURE2D_DESC sd{};
        sd.Width = static_cast<UINT>(rw);
        sd.Height = static_cast<UINT>(rh);
        sd.MipLevels = 1;
        sd.ArraySize = 1;
        sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.SampleDesc.Count = 1;
        sd.Usage = D3D11_USAGE_STAGING;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(m_impl->device->CreateTexture2D(
                &sd, nullptr, m_impl->readback.put())))
            return CtRhiError::kOutOfDeviceMemory;
        m_impl->readbackFormat = m_impl->targetFormat;
    }

    m_impl->ctx->CopyResource(m_impl->readback.get(), m_impl->lastTarget);

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(m_impl->ctx->Map(m_impl->readback.get(), 0, D3D11_MAP_READ, 0,
                                &mapped)))
        return CtRhiError::kOutOfDeviceMemory;

    const std::size_t rowBytes = static_cast<std::size_t>(rw) * 4u;
    // resize() may throw; this noexcept API must degrade, not terminate.
    try {
        m_impl->readbackPixels.resize(rowBytes * static_cast<std::size_t>(rh));
    } catch (...) {
        m_impl->ctx->Unmap(m_impl->readback.get(), 0);
        return CtRhiError::kOutOfDeviceMemory;
    }
    const auto* src = static_cast<const std::uint8_t*>(mapped.pData);
    for (int y = 0; y < rh; ++y) {
        std::memcpy(m_impl->readbackPixels.data() +
                        static_cast<std::size_t>(y) * rowBytes,
                    src + static_cast<std::size_t>(y) * mapped.RowPitch,
                    rowBytes);
    }
    m_impl->ctx->Unmap(m_impl->readback.get(), 0);

    out.pixels = m_impl->readbackPixels.data();
    out.width = rw;
    out.height = rh;
    out.format = m_impl->targetFormat == CtRhiPixelFormat::kRgba8UnormSrgb
                     ? CtRhiPixelFormat::kRgba8UnormSrgb
                     : CtRhiPixelFormat::kRgba8Unorm;
    out.bytesPerRow = rowBytes;
    return CtRhiError::kOk;
}

} // namespace crisp::rhi

#endif // CRISP_RHI_D3D11
