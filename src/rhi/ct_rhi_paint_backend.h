#pragma once

// ct_rhi_paint_backend.h - CtPaintBackend implementation on the RHI
// (crisp::rhi).
//
// THE translation layer, and the ONLY place where crisp::ui types meet the
// device API: commands -> premultiplied vertices -> batches -> device.
//
// Batch key = (pipeline, texture, scissor); the default scissor is the flush
// damage rect, while hasClip=true text commands scope their glyph batch to
// cmd.clip intersect surface (UI8 W1-a). Vertex upload is
// per-segment, so the 65536-vertex cap bounds a SEGMENT, not a frame
// (section 5.2).
//
// Part of the CRISP project. Pure C++17. Includes no platform header.

#include <cstddef>
#include <cstdint>
#include <memory>

#include "ct_glyph_atlas.h"
#include "ct_rhi_trace.h"
#include "event/ct_thread_affinity.h"
#include "ct_render_device.h"
#include "ui/ct_paint_backend.h"
#include "ui/ct_paint_cmd.h"
#include "ui/ct_paint_types.h"

namespace crisp::rhi {

/// RHI-backed paint surface.
class CtRhiPaintBackend final : public crisp::ui::CtPaintBackend {
public:
    /// Cross-frame diagnostics (section 7B) - the per-frame counters.
    struct Stats {
        std::uint64_t frameSeq = 0;
        std::uint32_t drawCalls = 0;
        std::uint32_t vertices = 0;
        std::uint32_t batches = 0;
        std::uint32_t atlasHits = 0;
        std::uint32_t atlasMisses = 0;
        std::uint32_t glyphsSkipped = 0;
        CtRhiError lastError = CtRhiError::kOk;
    };

    /// `device` / `rasterizer` are NOT owned (the caller keeps them alive for
    /// this backend's whole lifetime).
    ///
    /// TWO-PHASE construction: the ctor allocates NOTHING (so an OOM cannot
    /// terminate) and only records sizes; every allocation and failable
    /// resource creation happens in init(). A backend whose init() failed is
    /// INERT: size() is {0,0} and flush()/present() return false.
    CtRhiPaintBackend(CtRenderDevice& device, CtGlyphRasterizer& rasterizer,
                      const CtRhiSize& surfaceSize) noexcept;
    ~CtRhiPaintBackend() override;

    /// Allocate the CPU scratch, create the color target and both pipelines,
    /// and init the atlas pages. Allocation failure is MAPPED to
    /// kOutOfDeviceMemory (nothrow / catch), never propagated.
    CtRhiError init() noexcept;
    bool isReady() const noexcept { return m_ready; }

    /// OWNER-driven resize (section 5.5). Before init() it only records the
    /// pending size.
    CtRhiError resizeSurface(int width, int height) noexcept;

    /// TEST HOOK: shrink the per-segment vertex capacity so the mid-frame
    /// flush path (section 5.3 invariant 5) is reachable in a unit test -
    /// the production cap is 65536 vertices, i.e. ~10922 quads per segment.
    /// `vertices` is clamped to [6, kMaxVertices]; 0 restores the default.
    void setSegmentCapacityForTest(std::uint32_t vertices) noexcept;

    /// The persistent authoritative image (section 5.0).
    CtRhiTexture* colorTarget() noexcept { return m_colorTarget.get(); }

    // --- CtPaintBackend (signatures unchanged) ---------------------------
    crisp::ui::CtSize size() const noexcept override;
    void submitCommands(const crisp::ui::CtPaintCmd* cmds,
                        std::size_t count) noexcept override;
    void flush(const crisp::ui::CtRegion& damage) noexcept override;
    bool present(const crisp::ui::CtRect& rect) noexcept override;
    bool fontMetrics(const crisp::ui::CtFont& font,
                     const std::u16string_view& text,
                     crisp::ui::CtPaintMetrics& out) const noexcept override;

    const Stats& stats() const noexcept { return m_stats; }

    /// Cross-frame diagnostics (section 7B). NEVER cleared by flush: the ring
    /// is a timeline, so a regression stays diagnosable after the fact.
    const CtRhiTrace& trace() const noexcept { return m_trace; }

private:
    /// The size backing the current target (pending resize wins when valid).
    CtRhiSize effectiveSurfaceSize() const noexcept;
    /// The effective surface as UI device-coordinate rect.
    crisp::ui::CtRect effectiveSurfaceRect() const noexcept;
    /// Translate the pending batch and submit segment by segment.
    void translateAndDraw(const crisp::ui::CtPaintCmd* cmds,
                         std::size_t count,
                         const CtRhiRect& scissor) noexcept;
    /// Start a new batch for (pipeline, texture); flushes the previous one.
    void startBatch(CtRhiPipeline& pipeline, CtRhiTexture* pageTexture,
                    const CtRhiRect& scissor) noexcept;
    /// Frame helpers (split out of flush() for the 60-line rule).
    /// Draw one text command through the glyph atlas (RHI1b). Splits out
    /// of translateAndDraw() to keep both readable.
    void drawText(const crisp::ui::CtPaintCmd& cmd,
                  const CtRhiRect& scissor) noexcept;
    /// Draw one UI8 solid geometry command (line/ellipse/rect) using the
    /// shared CtPaintRaster spans so PixelBuffer/RHI pixels agree.
    void drawGeometry(const crisp::ui::CtPaintCmd& cmd,
                      const CtRhiRect& scissor) noexcept;
    /// Ensure the solid pipeline batch is active for `scissor`.
    void ensureSolidBatch(const CtRhiRect& scissor) noexcept;
    /// Emit one premultiplied solid quad in device coordinates.
    void emitSolidRect(const crisp::ui::CtRect& rect,
                       std::uint32_t rgba) noexcept;
    /// Emit one glyph quad (or count a miss); advances the pen.
    bool drawOneGlyph(const CtFontKey& key, char16_t cp, int& penX,
                      int penY, std::uint32_t rgba,
                      const CtRhiRect& scissor) noexcept;
    void beginFrameFor(const crisp::ui::CtRegion& damage) noexcept;
    bool startDeviceFrame() noexcept;
    void endDeviceFrame() noexcept;
    /// Submit the in-flight batch and reset the segment.
    void flushBatch() noexcept;
    /// Append one quad as two triangles; false when the segment is full.
    bool appendQuad(const CtRhiVertex quad[4]) noexcept;

    /// Thread guard (ct_paint_backend.h requires UI-thread affinity).
    crisp::event::CtThreadAffinity m_affinity;
    CtRenderDevice& m_device;        ///< NOT owned
    CtGlyphRasterizer& m_rasterizer; ///< NOT owned
    CtGlyphAtlas m_atlas;

    CtRhiSize m_surfaceSize{};
    /// The size to use at init(): set by a resizeSurface() that arrives
    /// BEFORE init(). Zero means "use m_surfaceSize".
    CtRhiSize m_pendingSize{};

    std::unique_ptr<CtRhiTexture> m_colorTarget;
    std::unique_ptr<CtRhiPipeline> m_solidPipeline;
    std::unique_ptr<CtRhiPipeline> m_glyphPipeline;
    /// Pre-allocated CPU scratch (kMaxVertices) - the zero-allocation path.
    std::unique_ptr<CtRhiVertex[]> m_vertexScratch;

    std::uint32_t m_vertexCount = 0;
    /// Effective per-segment capacity (kMaxVertices unless a test shrank it).
    std::uint32_t m_segmentCapacity = kMaxVertices;
    bool m_hasBatch = false;
    CtRhiDrawCmd m_batch{};
    bool m_ready = false;
    /// True when any stage of the last frame failed. present() then
    /// returns false so CtBackingStore keeps the damage (J2, section 5.3).
    bool m_frameFailed = false;

    /// Cross-frame phase ring (section 7B): 256 records, no per-record
    /// allocation.
    CtRhiTrace m_trace;
    const crisp::ui::CtPaintCmd* m_pendingCmds = nullptr;
    std::size_t m_pendingCount = 0;
    Stats m_stats;
};

} // namespace crisp::rhi
