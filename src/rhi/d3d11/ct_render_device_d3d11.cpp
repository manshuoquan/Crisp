// ct_render_device_d3d11.cpp - D3D11 backend implementation (crisp::rhi).
//
// RHI2: off-screen rendering + readback, so the GPU output can be compared
// pixel by pixel against the CPU reference device
// (docs/ui/11-rhi-architecture.md section 11). The window swap chain is RHI3.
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
#include <vector>
#include <new>

#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi.h>

namespace crisp::rhi {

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

    CtRhiSize size{};
    ID3D11Texture2D* currentTarget = nullptr; ///< NOT owned (the caller's)
    bool inFrame = false;
    /// The staging texture used by readRenderTarget (kept for reuse).
    /// Readback support: a CPU-visible staging copy plus its pixel store.
    mutable ComPtr<ID3D11Texture2D> readback;
    mutable std::vector<std::uint8_t> readbackPixels;
    /// The target of the LAST frame: readRenderTarget copies from it
    /// (beginFrame/endFrame only borrow the caller's texture).
    ID3D11Texture2D* lastTarget = nullptr; ///< NOT owned
};

CtRenderDeviceD3D11::CtRenderDeviceD3D11(Impl* impl) noexcept : m_impl(impl) {}

CtRenderDeviceD3D11::~CtRenderDeviceD3D11() { delete m_impl; }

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

    return std::unique_ptr<CtRenderDeviceD3D11>(
        new (std::nothrow) CtRenderDeviceD3D11(impl.release()));
}

bool CtRenderDeviceD3D11::supports(CtRhiFeature f) const noexcept {
    if (f == CtRhiFeature::kNone)
        return true;
    // Readback yes (RHI2's whole point); MSAA no (v1).
    return !hasFeature(f, CtRhiFeature::kMsaa);
}

CtRhiError CtRenderDeviceD3D11::attachSurface(
    const CtRhiSurfaceHandle& /*h*/) noexcept {
    // RHI3 adds the swap chain; RHI2 renders off-screen only.
    return CtRhiError::kOk;
}

void CtRenderDeviceD3D11::detachSurface() noexcept {}

CtRhiError CtRenderDeviceD3D11::resizeTarget(int w, int h) noexcept {
    if (w <= 0 || h <= 0)
        return CtRhiError::kTargetSizeInvalid;
    m_impl->size = CtRhiSize{w, h};
    m_impl->readback.reset(); // recreate lazily at the new size
    return CtRhiError::kOk;
}

std::unique_ptr<CtRhiTexture> CtRenderDeviceD3D11::createTexture(
    const CtRhiTextureDesc& d, CtRhiError& err) noexcept {
    err = CtRhiError::kOk;
    if (d.width <= 0 || d.height <= 0) {
        err = CtRhiError::kTargetSizeInvalid;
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
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (d.renderTarget)
        td.BindFlags |= D3D11_BIND_RENDER_TARGET;

    ComPtr<ID3D11Texture2D> tex;
    if (FAILED(m_impl->device->CreateTexture2D(&td, nullptr, tex.put()))) {
        err = CtRhiError::kOutOfDeviceMemory;
        return nullptr;
    }

    ComPtr<ID3D11ShaderResourceView> srv;
    if (FAILED(m_impl->device->CreateShaderResourceView(tex.get(), nullptr,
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
    if (d.colorFormat != CtRhiPixelFormat::kRgba8Unorm &&
        !d.sampleTexture) {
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

    // Reuse the shaders compiled at creation (same source).
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    // Clone the shared shader pointers by AddRef.
    if (d.sampleTexture) {
        vs.reset();
        ps.reset();
        m_impl->glyphVs.get()->AddRef();
        m_impl->glyphPs.get()->AddRef();
        // ComPtr::putReplace cannot adopt; take ownership explicitly.
        *vs.putReplace() = m_impl->glyphVs.get();
        *ps.putReplace() = m_impl->glyphPs.get();
    } else {
        m_impl->solidVs.get()->AddRef();
        m_impl->solidPs.get()->AddRef();
        *vs.putReplace() = m_impl->solidVs.get();
        *ps.putReplace() = m_impl->solidPs.get();
    }

    auto out = std::unique_ptr<CtRhiPipeline>(
        new (std::nothrow) CtD3D11Pipeline(d, std::move(vs), std::move(ps),
                                           std::move(il), d.sampleTexture));
    if (!out)
        err = CtRhiError::kOutOfDeviceMemory;
    return out;
}

CtRhiError CtRenderDeviceD3D11::beginFrame(CtRhiTexture* colorTarget) noexcept {
    if (!m_impl->device || m_impl->inFrame)
        return CtRhiError::kResourceLimit;
    auto* tex = dynamic_cast<CtD3D11Texture*>(colorTarget);
    if (!tex || !tex->rtv())
        return CtRhiError::kResourceLimit;

    m_impl->currentTarget = tex->texture();
    m_impl->lastTarget = tex->texture(); // readback after endFrame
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
    std::memcpy(mapped.pData, verts,
                static_cast<std::size_t>(count) * sizeof(CtRhiVertex));
    m_impl->ctx->Unmap(m_impl->streamVb.get(), 0);

    const UINT stride = sizeof(CtRhiVertex);
    const UINT offset = 0;
    ID3D11Buffer* vb = m_impl->streamVb.get();
    m_impl->ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
    m_impl->ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceD3D11::uploadTexture(CtRhiTexture& tex,
                                              const CtRhiRect& region,
                                              const void* pixels,
                                              std::size_t bytesPerRow) noexcept {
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
    const CtRhiRect& /*dirtyHint*/) noexcept {
    // RHI2 has no swap chain; the persistent target IS the image.
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceD3D11::present() noexcept {
    // RHI3 adds the real present.
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceD3D11::readRenderTarget(CtRhiReadback& out) noexcept {
    if (!m_impl->currentTarget && m_impl->size.width <= 0)
        return CtRhiError::kReadbackUnsupported;
    if (m_impl->size.width <= 0 || m_impl->size.height <= 0)
        return CtRhiError::kReadbackUnsupported;

    // Reuse a STAGING texture: readback needs CPU-visible memory.
    if (!m_impl->readback) {
        D3D11_TEXTURE2D_DESC sd{};
        sd.Width = static_cast<UINT>(m_impl->size.width);
        sd.Height = static_cast<UINT>(m_impl->size.height);
        sd.MipLevels = 1;
        sd.ArraySize = 1;
        sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.SampleDesc.Count = 1;
        sd.Usage = D3D11_USAGE_STAGING;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(m_impl->device->CreateTexture2D(
                &sd, nullptr, m_impl->readback.put())))
            return CtRhiError::kOutOfDeviceMemory;
    }
    if (!m_impl->lastTarget) {
        return CtRhiError::kReadbackUnsupported;
    }

    m_impl->ctx->CopyResource(m_impl->readback.get(), m_impl->lastTarget);

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(m_impl->ctx->Map(m_impl->readback.get(), 0, D3D11_MAP_READ, 0,
                                &mapped)))
        return CtRhiError::kOutOfDeviceMemory;

    const std::size_t rowBytes =
        static_cast<std::size_t>(m_impl->size.width) * 4u;
    m_impl->readbackPixels.resize(rowBytes *
                                  static_cast<std::size_t>(m_impl->size.height));
    const auto* src = static_cast<const std::uint8_t*>(mapped.pData);
    for (int y = 0; y < m_impl->size.height; ++y) {
        std::memcpy(m_impl->readbackPixels.data() +
                        static_cast<std::size_t>(y) * rowBytes,
                    src + static_cast<std::size_t>(y) * mapped.RowPitch,
                    rowBytes);
    }
    m_impl->ctx->Unmap(m_impl->readback.get(), 0);

    out.pixels = m_impl->readbackPixels.data();
    out.width = m_impl->size.width;
    out.height = m_impl->size.height;
    out.format = CtRhiPixelFormat::kRgba8Unorm;
    out.bytesPerRow = rowBytes;
    return CtRhiError::kOk;
}

} // namespace crisp::rhi

#endif // CRISP_RHI_D3D11
