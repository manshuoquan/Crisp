#pragma once

// ct_render_device_d3d11.h - D3D11 backend (crisp::rhi, RHI2/RHI3).
//
// The FIRST real GPU backend. See docs/ui/11-rhi-architecture.md section 4.6
// for the interface contract and section 9A for the shader/blend decisions.
//
// SCOPE: off-screen rendering into the persistent color target plus readback
// (RHI2), then the window swap chain and present (RHI3). The window is
// BORROWED from UI3's CtPlatformWindow: the RHI owns the swap chain, never
// the HWND (section 6).
//
// COMPILE GUARD: this header only exists when CRISP_RHI_D3D11 is ON. The core
// library must stay platform-free (section 9), so the D3D11 source is opt-in.
//
// Part of the CRISP project.

#ifdef CRISP_RHI_D3D11

#include <cstddef>
#include <cstdint>
#include <memory>

#include "ct_render_device.h"
#include "event/ct_thread_affinity.h" // crisp::event::CtThreadAffinity

namespace crisp::rhi {

/// D3D11 implementation of CtRenderDevice (off-screen rendering + readback in
/// RHI2; the window swap chain and present in RHI3).
class CtRenderDeviceD3D11 final : public CtRenderDevice {
public:
    /// Creates the device + the shaders. On failure returns nullptr and sets
    /// `err` (no exception escapes).
    static std::unique_ptr<CtRenderDeviceD3D11> create(
        const CtRhiDeviceDesc& desc, CtRhiError& err) noexcept;

    ~CtRenderDeviceD3D11() override;

    CtRenderDeviceD3D11(const CtRenderDeviceD3D11&) = delete;
    CtRenderDeviceD3D11& operator=(const CtRenderDeviceD3D11&) = delete;

    // --- CtRenderDevice ---
    CtRhiApi api() const noexcept override { return CtRhiApi::kD3D11; }
    bool supports(CtRhiFeature f) const noexcept override;

    CtRhiError attachSurface(const CtRhiSurfaceHandle& h) noexcept override;
    void detachSurface() noexcept override;
    CtRhiError registerSurface(const CtRhiSurfaceHandle& h,
                               CtRhiSurfaceId& outId) noexcept override;
    CtRhiError unregisterSurface(CtRhiSurfaceId id) noexcept override;
    CtRhiError selectSurface(CtRhiSurfaceId id) noexcept override;
    CtRhiSurfaceId activeSurface() const noexcept override;
    CtRhiError resizeTarget(int w, int h) noexcept override;

    std::unique_ptr<CtRhiTexture> createTexture(
        const CtRhiTextureDesc& d, CtRhiError& err) noexcept override;
    std::unique_ptr<CtRhiBuffer> createBuffer(
        const CtRhiBufferDesc& d, CtRhiError& err) noexcept override;
    std::unique_ptr<CtRhiPipeline> createPipeline(
        const CtRhiPipelineDesc& d, CtRhiError& err) noexcept override;

    CtRhiError beginFrame(CtRhiTexture* colorTarget) noexcept override;
    CtRhiError uploadVertices(const CtRhiVertex* verts,
                              std::uint32_t count) noexcept override;
    CtRhiError uploadTexture(CtRhiTexture& tex, const CtRhiRect& region,
                             const void* pixels,
                             std::size_t bytesPerRow) noexcept override;
    void draw(const CtRhiDrawCmd* cmds, std::size_t count) noexcept override;
    CtRhiError endFrame() noexcept override;
    CtRhiError blitColorTargetToBackbuffer(
        const CtRhiRect& dirtyHint) noexcept override;
    CtRhiError present() noexcept override;
    CtRhiError readRenderTarget(CtRhiReadback& out) noexcept override;

    /// True when a real device exists (tests skip the suite otherwise).
    bool valid() const noexcept { return m_impl != nullptr; }

    /// RHI6 test hooks: count successful uploads and live target records.
    std::uint64_t uploadVerticesCallCountForTest() const noexcept;
    std::size_t registeredSurfaceCountForTest() const noexcept;

    /// Format of the color target used by the most recent beginFrame.
    /// Owner-thread only; a foreign call is refused by the device affinity.
    CtRhiPixelFormat capturedFormatForTest() const noexcept;

private:
    struct Impl;      ///< keeps the D3D types out of this header
    struct DxSurface; ///< one borrowed window target (RHI6)

    /// (Re)create the swap chain for the attached HWND. Uses the BITBLT
    /// model (DXGI_SWAP_EFFECT_DISCARD): Intel Iris Xe drivers crash
    /// IDXGISwapChain1::Present1 in 32-bit processes, so the classic
    /// IDXGISwapChain::Present path is kept (see 11-rhi-architecture.md).
    /// Called by attachSurface; a windowed resizeTarget resizes the existing
    /// chain in place (ResizeBuffers) instead of rebuilding it - DXGI allows
    /// exactly one chain per window, so a rebuild would require releasing
    /// the old one first, which is the "bound window loses its chain" hazard
    /// this function's build-then-release ordering exists to prevent.
    CtRhiError recreateSwapChain() noexcept;

    // --- RHI6 multi-target helpers ---
    CtRhiSurfaceId resolveSurfaceId(const Impl& impl,
                                    CtRhiSurfaceId id) const noexcept;
    DxSurface* findSurface(Impl& impl, CtRhiSurfaceId realId) noexcept;
    CtRhiError createSurfaceChain(HWND hwnd, DxSurface& out) noexcept;
    void syncActiveMirror(Impl& impl, DxSurface* surface) noexcept;

    explicit CtRenderDeviceD3D11(Impl* impl) noexcept;

    /// Thread guard anchor (AGENTS.md principle 4): bound to the creating
    /// thread, asserted by every public entry point.
    crisp::event::CtThreadAffinity m_affinity;

    Impl* m_impl = nullptr;
};

} // namespace crisp::rhi

#endif // CRISP_RHI_D3D11
