#pragma once

// ct_render_device_ref.h - CPU reference device (crisp::rhi).
//
// Software-rasterizes the SAME vertex stream the GPU backend receives. This
// is what makes pixels verifiable without a GPU (RHI1a) and what the D3D11 /
// OpenGL backends are compared against (RHI2/RHI4).
//
// FRAME SEMANTICS (docs/ui/11-rhi-architecture.md section 4A.3): the color
// target PERSISTS across frames (no per-frame clear), a flush only touches
// the damage rect, sampling is NEAREST with clamp-to-edge, blending is
// premultiplied alpha. Without this the pixel comparison has no common
// baseline.
//
// Part of the CRISP project. Pure C++17, zero Qt/Win32 dependency.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "ct_render_device.h"
#include "event/ct_thread_affinity.h" // crisp::event::CtThreadAffinity

namespace crisp::rhi {

/// Barycentric interpolation setup for one triangle (shared by the rasterizer
/// helpers).
struct CtRefBary {
    float invArea = 0.0f;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0, x2 = 0, y2 = 0;

    /// Weights of the three vertices at a pixel centre. The standard
    /// sub-triangle form, with w[0] belonging to vertex 0.
    void weights(int px, int py, float w[3]) const noexcept {
        const float sx = static_cast<float>(px) + 0.5f;
        const float sy = static_cast<float>(py) + 0.5f;
        w[0] = ((x1 - sx) * (y2 - sy) - (x2 - sx) * (y1 - sy)) * invArea;
        w[1] = ((x2 - sx) * (y0 - sy) - (x0 - sx) * (y2 - sy)) * invArea;
        w[2] = 1.0f - w[0] - w[1];
    }
};

/// The CPU texture implementation (defined in the .cpp). Forwarddeclared so the private rasterizer helper can name it without
/// exposing the type in the public surface.
class CtRefTexture;

/// CPU rasterizer for the RHI vertex stream (RGBA8 only).
class CtRenderDeviceRef final : public CtRenderDevice {
public:
    explicit CtRenderDeviceRef(const CtRhiSize& surfaceSize) noexcept;
    ~CtRenderDeviceRef() override;

    // --- CtRenderDevice ---
    CtRhiApi api() const noexcept override { return CtRhiApi::kRef; }
    bool supports(CtRhiFeature f) const noexcept override;

    CtRhiError attachSurface(const CtRhiSurfaceHandle& h) noexcept override;
    void detachSurface() noexcept override;
    CtRhiError resizeTarget(int w, int h) noexcept override;

    std::unique_ptr<CtRhiTexture> createTexture(const CtRhiTextureDesc& d,
                                                CtRhiError& err) noexcept override;
    std::unique_ptr<CtRhiBuffer> createBuffer(const CtRhiBufferDesc& d,
                                              CtRhiError& err) noexcept override;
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

    /// The persistent color target (RGBA8, surface-sized). Tests and the
    /// pixel comparison read the FULL frame from here.
    const std::uint8_t* pixels() const noexcept;
    int width() const noexcept { return m_size.width; }
    int height() const noexcept { return m_size.height; }
    std::size_t bytesPerRow() const noexcept {
        return static_cast<std::size_t>(m_size.width) * 4u;
    }
    /// Format of the color target used by the most recent beginFrame.
    /// Owner-thread only; a foreign call is refused by the device affinity.
    CtRhiPixelFormat capturedFormatForTest() const noexcept;

private:
    /// Rasterize one triangle (barycentric UV + colour interpolation,
    /// top-left fill rule). Split out of draw() to respect the 60-line
    /// rule and to keep the two shading paths readable.
    void rasterizeTriangle(const CtRhiVertex& a, const CtRhiVertex& b,
                           const CtRhiVertex& c, const CtRhiTexture* tex,
                           int sx0, int sy0, int sx1, int sy1) noexcept;
    /// Triangle setup: finite check, clip box, barycentric weights.
    bool setupTriangle(const CtRhiVertex& a, const CtRhiVertex& b,
                       const CtRhiVertex& c, int sx0, int sy0, int sx1,
                       int sy1, CtRefBary& bary, int box[4]) noexcept;
    /// Shade one covered pixel (colour/UV interpolation + blend).
    void shadePixel(std::uint8_t* px, const CtRhiVertex& a,
                    const CtRhiVertex& b, const CtRhiVertex& c,
                    const CtRefBary& bary, int x, int y,
                    const CtRefTexture* tex) noexcept;
    void clearTarget() noexcept;

    /// Thread guard anchor (AGENTS.md principle 4): bound to the creating
    /// thread, asserted by every mutating entry point.
    crisp::event::CtThreadAffinity m_affinity;

    CtRhiSize m_size;
    std::vector<std::uint8_t> m_target; ///< persistent RGBA8
    std::vector<CtRhiVertex> m_vertices;
    CtRhiVertex* m_streamBase = nullptr; ///< device-owned stream, set per segment
    std::uint32_t m_streamCount = 0;
    CtRhiPixelFormat m_targetFormat = CtRhiPixelFormat::kRgba8Unorm;
    bool m_inFrame = false;
};

} // namespace crisp::rhi
