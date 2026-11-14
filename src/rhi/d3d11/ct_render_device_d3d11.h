#pragma once

// ct_render_device_d3d11.h - D3D11 backend (crisp::rhi, RHI2).
//
// The FIRST real GPU backend. See docs/ui/11-rhi-architecture.md section 4.6
// for the interface contract and section 9A for the shader/blend decisions.
//
// SCOPE (RHI2): off-screen rendering into the persistent color target plus
// readback, so the output can be compared pixel by pixel against
// CtRenderDeviceRef. The window swap chain lands in RHI3.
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

namespace crisp::rhi {

/// D3D11 implementation of CtRenderDevice (off-screen only in RHI2).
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

private:
    struct Impl; ///< keeps the D3D types out of this header
    explicit CtRenderDeviceD3D11(Impl* impl) noexcept;

    Impl* m_impl = nullptr;
};

} // namespace crisp::rhi

#endif // CRISP_RHI_D3D11
