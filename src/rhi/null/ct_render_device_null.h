#pragma once

// ct_render_device_null.h - headless capture device (crisp::rhi).
//
// Records the submitted vertex stream and draw commands so geometry can be
// asserted WITHOUT a GPU. Counting alone is not enough: coordinate, colour
// and UV mistakes must fail here, not three milestones later
// (docs/ui/11-rhi-architecture.md section 4A.2 / section 8).
//
// Part of the CRISP project. Pure C++17, zero Qt/Win32 dependency.

#include <cstddef>
#include <cstdint>
#include <new>
#include <vector>

#include "ct_render_device.h"
#include "event/ct_thread_affinity.h" // crisp::event::CtThreadAffinity

namespace crisp::rhi {

/// Headless device: captures everything, renders nothing.
class CtRenderDeviceNull final : public CtRenderDevice {
public:
    explicit CtRenderDeviceNull(const CtRhiSize& surfaceSize) noexcept;
    ~CtRenderDeviceNull() override;

    // --- CtRenderDevice ---
    CtRhiApi api() const noexcept override { return CtRhiApi::kNull; }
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

    // --- capture (the test surface) --------------------------------------
    /// The vertices uploaded this frame, in submission order.
    const CtRhiVertex* capturedVertices(std::uint32_t& count) const noexcept;
    /// CRC32 of the whole captured vertex stream (golden assertions).
    std::uint32_t capturedVertexCrc() const noexcept;
    /// The draw commands of the last frame.
    const CtRhiDrawCmd* capturedDraws(std::size_t& count) const noexcept;
    /// Format of the color target used by the most recent beginFrame.
    /// Owner-thread only; a foreign call is refused by the device affinity.
    CtRhiPixelFormat capturedFormatForTest() const noexcept;
    /// Frame bookkeeping.
    std::uint32_t beginFrameCount() const noexcept { return m_beginFrames; }
    std::uint32_t endFrameCount() const noexcept { return m_endFrames; }
    std::uint32_t presentCount() const noexcept { return m_presents; }
    std::uint32_t blitCount() const noexcept { return m_blits; }
    CtRhiRect lastBlitDirtyHint() const noexcept { return m_lastDirtyHint; }

    // --- failure injection (section 7A) ----------------------------------
    void failNextBeginFrame() noexcept { m_failBeginFrame = true; }
    void failNextPresent() noexcept { m_failPresent = true; }
    void failNextCreateTexture() noexcept { m_failCreateTexture = true; }
    void failNextUploadVertices() noexcept { m_failUploadVertices = true; }

private:
    /// Thread guard anchor: the device is bound to its creating thread. Every
    /// mutating entry point asserts this (debug abort / release degrade), the
    /// same discipline as CtPaintBackendPixelBuffer (AGENTS.md principle 4).
    crisp::event::CtThreadAffinity m_affinity;

    CtRhiSize m_size;
    std::vector<CtRhiVertex> m_vertices; ///< reset per frame
    std::vector<CtRhiDrawCmd> m_draws;   ///< reset per frame

    std::uint32_t m_beginFrames = 0;
    std::uint32_t m_endFrames = 0;
    std::uint32_t m_presents = 0;
    std::uint32_t m_blits = 0;
    CtRhiRect m_lastDirtyHint{};

    bool m_inFrame = false;
    CtRhiPixelFormat m_capturedFormat = CtRhiPixelFormat::kRgba8Unorm;
    bool m_failBeginFrame = false;
    bool m_failPresent = false;
    bool m_failCreateTexture = false;
    bool m_failUploadVertices = false;
};

} // namespace crisp::rhi
