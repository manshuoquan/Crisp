// ct_rhi_paint_backend.cpp - CtPaintBackend on the RHI (crisp::rhi).
//
// The ONLY place where crisp::ui types meet the device API. RHI1a implements
// the SOLID path (fillRect -> premultiplied quad -> batch -> draw); the glyph
// path lands in RHI1b.
//
// Batch key = (pipeline, texture, scissor); default scissor is the flush
// damage rect, with per-command clip scissor for hasClip=true text (UI8 W1-a).
// Uploads are per segment, so kMaxVertices bounds a segment, not a frame
// (docs/ui/11-rhi-architecture.md sections 5.2 / 5.3).
//
// Part of the CRISP project. Pure C++17. Includes no platform header.

#include "ct_rhi_paint_backend.h"

#include <algorithm>
#include <cassert>
#include <climits>
#include <new>

#include "ct_glyph_rasterizer.h"
#include "ui/ct_paint_raster.h"

namespace crisp::rhi {

namespace {

/// Premultiply a UI colour into the packed vertex word. Premultiplied alpha
/// is an invariant of the GPU path: without it, edges fringe black.
std::uint32_t premultiply(const crisp::ui::CtColor& c) noexcept {
    const std::uint32_t a = c.a;
    const std::uint32_t r = static_cast<std::uint32_t>(c.r) * a / 255u;
    const std::uint32_t g = static_cast<std::uint32_t>(c.g) * a / 255u;
    const std::uint32_t b = static_cast<std::uint32_t>(c.b) * a / 255u;
    return r | (g << 8) | (b << 16) | (a << 24);
}

/// The 4 corners of an axis-aligned rect (TL, TR, BR, BL).
void quadCorners(const crisp::ui::CtRect& r, float x[4], float y[4]) noexcept {
    x[0] = static_cast<float>(r.x);
    y[0] = static_cast<float>(r.y);
    x[1] = static_cast<float>(r.x + r.width);
    y[1] = static_cast<float>(r.y);
    x[2] = static_cast<float>(r.x + r.width);
    y[2] = static_cast<float>(r.y + r.height);
    x[3] = static_cast<float>(r.x);
    y[3] = static_cast<float>(r.y + r.height);
}

/// Compare two scissor rects by value (batch-key component).
bool sameRect(const CtRhiRect& a, const CtRhiRect& b) noexcept {
    return a.x == b.x && a.y == b.y && a.width == b.width &&
           a.height == b.height;
}

/// Clamp a uint32 device extent into the int coordinate range.
int toIntExtent(std::uint32_t v) noexcept {
    return v > static_cast<std::uint32_t>(INT_MAX)
               ? INT_MAX
               : static_cast<int>(v);
}

} // namespace

CtRhiPaintBackend::CtRhiPaintBackend(CtRenderDevice& device,
                                     CtGlyphRasterizer& rasterizer,
                                     const CtRhiSize& surfaceSize) noexcept
    : m_device(device), m_rasterizer(rasterizer), m_surfaceSize(surfaceSize) {
    // ZERO allocation: an OOM in a ctor cannot be reported (section 4.7).
}

CtRhiPaintBackend::~CtRhiPaintBackend() = default;

CtRhiSize CtRhiPaintBackend::effectiveSurfaceSize() const noexcept {
    return (m_pendingSize.width > 0 && m_pendingSize.height > 0)
               ? m_pendingSize
               : m_surfaceSize;
}

crisp::ui::CtRect CtRhiPaintBackend::effectiveSurfaceRect() const noexcept {
    const CtRhiSize size = effectiveSurfaceSize();
    return crisp::ui::CtRect{0, 0, toIntExtent(size.width),
                             toIntExtent(size.height)};
}

CtRhiError CtRhiPaintBackend::init() noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    if (m_ready)
        return CtRhiError::kOk;

    const CtRhiSize size = effectiveSurfaceSize();
    if (size.width <= 0 || size.height <= 0) {
        m_trace.record(CtRhiPhase::kDegraded, 0, 
                       static_cast<std::uint32_t>(CtRhiError::kTargetSizeInvalid));
        return CtRhiError::kTargetSizeInvalid;
    }

    try {
        m_vertexScratch.reset(new CtRhiVertex[kMaxVertices]);
    } catch (...) {
        return CtRhiError::kOutOfDeviceMemory;
    }

    CtRhiError err = CtRhiError::kOk;
    CtRhiTextureDesc targetDesc;
    targetDesc.width = size.width;
    targetDesc.height = size.height;
    targetDesc.format = CtRhiPixelFormat::kRgba8Unorm;
    targetDesc.renderTarget = true;
    m_colorTarget = m_device.createTexture(targetDesc, err);
    if (!m_colorTarget) {
        const CtRhiError e =
            err == CtRhiError::kOk ? CtRhiError::kDeviceCreationFailed : err;
        m_trace.record(CtRhiPhase::kDegraded, 0,
                       static_cast<std::uint32_t>(e));
        return e;
    }

    CtRhiPipelineDesc solidDesc;
    solidDesc.sampleTexture = false;
    m_solidPipeline = m_device.createPipeline(solidDesc, err);
    if (!m_solidPipeline)
        return err == CtRhiError::kOk ? CtRhiError::kDeviceCreationFailed : err;

    CtRhiPipelineDesc glyphDesc;
    glyphDesc.sampleTexture = true;
    m_glyphPipeline = m_device.createPipeline(glyphDesc, err);
    if (!m_glyphPipeline)
        return err == CtRhiError::kOk ? CtRhiError::kDeviceCreationFailed : err;

    const CtRhiError atlasErr = m_atlas.initPages(m_device, m_rasterizer);
    if (atlasErr != CtRhiError::kOk)
        return atlasErr;

    m_ready = true;
    return CtRhiError::kOk;
}

void CtRhiPaintBackend::setSegmentCapacityForTest(
    std::uint32_t vertices) noexcept {
    if (vertices == 0) {
        m_segmentCapacity = kMaxVertices;
        return;
    }
    m_segmentCapacity = vertices < 6u ? 6u : (vertices > kMaxVertices ? kMaxVertices : vertices);
}

CtRhiError CtRhiPaintBackend::resizeSurface(int width, int height) noexcept {
    // Section 5.5: resizeSurface must run on the device thread; a concurrent
    // call would swap m_colorTarget under a live flush.
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    if (width <= 0 || height <= 0)
        return CtRhiError::kTargetSizeInvalid;
    m_pendingSize = CtRhiSize{width, height};
    if (!m_ready)
        return CtRhiError::kOk; // recorded; init() will pick it up

    const CtRhiError devErr = m_device.resizeTarget(width, height);
    if (devErr != CtRhiError::kOk) {
        m_ready = false;
        return devErr;
    }

    CtRhiError err = CtRhiError::kOk;
    CtRhiTextureDesc targetDesc;
    targetDesc.width = width;
    targetDesc.height = height;
    targetDesc.renderTarget = true;
    m_colorTarget = m_device.createTexture(targetDesc, err);
    if (!m_colorTarget) {
        m_ready = false;
        return err == CtRhiError::kOk ? CtRhiError::kDeviceCreationFailed : err;
    }
    return CtRhiError::kOk;
}

crisp::ui::CtSize CtRhiPaintBackend::size() const noexcept {
    // ct_paint_backend.h requires the thread guard here too; degrading to an
    // empty size makes the painter refuse the session (same as PixelBuffer).
    if (!m_affinity.assertSameThread())
        return crisp::ui::CtSize{};
    if (!m_ready)
        return crisp::ui::CtSize{};
    const CtRhiSize size = effectiveSurfaceSize();
    return crisp::ui::CtSize{size.width, size.height};
}

void CtRhiPaintBackend::submitCommands(const crisp::ui::CtPaintCmd* cmds,
                                       std::size_t count) noexcept {
    if (!m_affinity.assertSameThread())
        return;
    // The batch stays valid until the synchronous flush (interface contract).
    m_pendingCmds = cmds;
    m_pendingCount = count;
}

bool CtRhiPaintBackend::appendQuad(const CtRhiVertex quad[4]) noexcept {
    if (m_vertexCount + 6 > m_segmentCapacity)
        flushBatch(); // segment full: submit it, keep zero allocation
    if (m_vertexCount + 6 > m_segmentCapacity)
        return false; // cannot happen (one quad is far below the cap)

    m_vertexScratch[m_vertexCount++] = quad[0];
    m_vertexScratch[m_vertexCount++] = quad[1];
    m_vertexScratch[m_vertexCount++] = quad[2];
    m_vertexScratch[m_vertexCount++] = quad[0];
    m_vertexScratch[m_vertexCount++] = quad[2];
    m_vertexScratch[m_vertexCount++] = quad[3];
    return true;
}

void CtRhiPaintBackend::startBatch(CtRhiPipeline& pipeline,
                                   CtRhiTexture* pageTexture,
                                   const CtRhiRect& scissor) noexcept {
    m_batch.pipeline = &pipeline;
    m_batch.texture = pageTexture;
    m_batch.scissor = scissor;
    m_batch.firstVertex = 0;
    m_batch.vertexCount = 0;
    m_hasBatch = true;
}

void CtRhiPaintBackend::flushBatch() noexcept {
    if (!m_hasBatch || m_vertexCount == 0)
        return;

    const CtRhiError upErr =
        m_device.uploadVertices(m_vertexScratch.get(), m_vertexCount);
    if (upErr != CtRhiError::kOk) {
        // Section 5.3: keep drawing the remaining segments, but the frame is
        // BAD - present() must report failure so the caller keeps its damage
        // and retries. Without this the persistent target keeps a hole that
        // no later frame would ever repaint.
        m_stats.lastError = upErr;
        m_frameFailed = true;
        m_trace.record(CtRhiPhase::kDegraded, m_stats.frameSeq,
                       static_cast<std::uint32_t>(upErr));
        m_vertexCount = 0;
        return;
    }

    m_batch.firstVertex = 0; // segment-relative (section 5.2)
    m_batch.vertexCount = m_vertexCount;
    m_device.draw(&m_batch, 1);

    m_stats.batches++;
    m_stats.drawCalls++;
    m_stats.vertices += m_vertexCount;
    m_trace.record(CtRhiPhase::kBatchFlush, m_stats.frameSeq,
                   static_cast<std::uint32_t>(m_stats.batches));
    m_vertexCount = 0;
}

void CtRhiPaintBackend::ensureSolidBatch(
    const CtRhiRect& scissor) noexcept {
    if (!m_solidPipeline)
        return;
    if (!m_hasBatch || m_batch.pipeline != m_solidPipeline.get() ||
        m_batch.texture != nullptr) {
        flushBatch();
        startBatch(*m_solidPipeline, nullptr, scissor);
    }
}

void CtRhiPaintBackend::emitSolidRect(
    const crisp::ui::CtRect& rect, std::uint32_t rgba) noexcept {
    // Caller (drawGeometry) has already activated the solid batch/scissor.
    if (!m_solidPipeline || !m_hasBatch || rect.isEmpty())
        return;
    float cx[4];
    float cy[4];
    quadCorners(rect, cx, cy);
    const CtRhiVertex quad[4] = {
        CtRhiVertex{cx[0], cy[0], 0, 0, rgba},
        CtRhiVertex{cx[1], cy[1], 0, 0, rgba},
        CtRhiVertex{cx[2], cy[2], 0, 0, rgba},
        CtRhiVertex{cx[3], cy[3], 0, 0, rgba},
    };
    appendQuad(quad);
}

void CtRhiPaintBackend::drawGeometry(
    const crisp::ui::CtPaintCmd& cmd, const CtRhiRect& scissor) noexcept {
    const crisp::ui::CtRect surface = effectiveSurfaceRect();
    const crisp::ui::CtRect clip =
        crisp::ui::detail::CtPaintRaster::effectiveClip(
            cmd.clip, surface, cmd.hasClip);
    ensureSolidBatch(scissor);
    const std::uint32_t rgba = premultiply(cmd.color);
    switch (cmd.type) {
    case crisp::ui::CtPaintCmdType::kFillRect:
        // Raw batches without an explicit clip keep their own cmd.rect.
        emitSolidRect(cmd.hasClip
                          ? clip
                          : crisp::ui::detail::CtPaintRaster::clipRect(
                                cmd.rect, surface, false, crisp::ui::CtRect{}),
                      rgba);
        break;
    case crisp::ui::CtPaintCmdType::kDrawLine:
        crisp::ui::detail::CtPaintRaster::forEachLinePixel(
            cmd.origin, cmd.end, cmd.thickness, [&](int x, int y) {
                if (crisp::ui::detail::CtPaintRaster::clipPixel(
                        x, y, surface, clip, cmd.hasClip))
                    emitSolidRect(crisp::ui::CtRect{x, y, 1, 1}, rgba);
            });
        break;
    case crisp::ui::CtPaintCmdType::kFillEllipse:
        crisp::ui::detail::CtPaintRaster::forEachEllipseSpan(
            cmd.rect, [&](int y, int x0, int x1) {
                std::int64_t lo = x0;
                std::int64_t hi = x1;
                if (crisp::ui::detail::CtPaintRaster::clipSpan(
                        y, lo, hi, surface, clip, cmd.hasClip)) {
                    const int sx = static_cast<int>(lo);
                    emitSolidRect(
                        crisp::ui::CtRect{sx, y, static_cast<int>(hi) - sx, 1},
                        rgba);
                }
            });
        break;
    default:
        assert(false && "CtRhiPaintBackend::drawGeometry: unexpected type");
        break;
    }
}

void CtRhiPaintBackend::translateAndDraw(const crisp::ui::CtPaintCmd* cmds,
                                         std::size_t count,
                                         const CtRhiRect& scissor) noexcept {
    // The batch is single-use (ct_paint_backend.h): the pointer is a
    // parameter, never stored, so a stale one cannot be replayed.
    if (!cmds || count == 0)
        return;
    for (std::size_t i = 0; i < count; ++i) {
        const crisp::ui::CtPaintCmd& cmd = cmds[i];
        switch (cmd.type) {
        case crisp::ui::CtPaintCmdType::kDrawText:
            drawText(cmd, scissor);
            break;
        case crisp::ui::CtPaintCmdType::kFillRect:
        case crisp::ui::CtPaintCmdType::kDrawLine:
        case crisp::ui::CtPaintCmdType::kFillEllipse:
            drawGeometry(cmd, scissor);
            break;
        case crisp::ui::CtPaintCmdType::kDrawArc:
            assert(false && "kDrawArc is implemented in UI8 W1-d");
            break;
        default:
            assert(false && "CtRhiPaintBackend: unknown paint command");
            break;
        }
    }
    flushBatch();
}

bool CtRhiPaintBackend::drawOneGlyph(const CtFontKey& key, char16_t cp,
                                    int& penX, int penY,
                                    std::uint32_t rgba,
                                    const CtRhiRect& scissor) noexcept {
    CtGlyphAtlas::Cell cell;
    // Hit = usable this frame; a miss rasterizes + stages for the NEXT frame
    // (deferred upload, section 5.2) and counts as skipped now.
    if (!m_atlas.ensure(key, cp, cell)) {
        m_stats.atlasMisses++;
        m_stats.glyphsSkipped++;
        m_trace.record(m_atlas.full() ? CtRhiPhase::kAtlasFull
                                      : CtRhiPhase::kAtlasMiss,
                       m_stats.frameSeq, static_cast<std::uint32_t>(cp));
        // The pen still advances: otherwise the NEXT glyph of this string
        // would be drawn at this glyph's position and the line would shift.
        if (cell.advance > 0)
            penX += cell.advance;
        return false;
    }
    m_stats.atlasHits++;

    CtRhiTexture* page = m_atlas.pageTexture(cell.page);
    if (!page) {
        m_stats.glyphsSkipped++;
        return false;
    }
    // Batch key = (glyph pipeline, PAGE texture, scissor): any change flushes
    // so per-command text clips cannot leak into neighbouring commands.
    if (!m_hasBatch || m_batch.pipeline != m_glyphPipeline.get() ||
        m_batch.texture != page || !sameRect(m_batch.scissor, scissor)) {
        flushBatch();
        startBatch(*m_glyphPipeline, page, scissor);
    }

    // Ink box: the glyph origin sits on the baseline, the cell top is
    // bearingY above it (Y down).
    const int gx = penX + cell.bearingX;
    const int gy = penY - cell.bearingY;
    const auto fx = static_cast<float>(gx);
    const auto fy = static_cast<float>(gy);
    const auto fw = static_cast<float>(cell.width);
    const auto fh = static_cast<float>(cell.height);
    const CtRhiVertex quad[4] = {
        CtRhiVertex{fx, fy, cell.u0, cell.v0, rgba},
        CtRhiVertex{fx + fw, fy, cell.u1, cell.v0, rgba},
        CtRhiVertex{fx + fw, fy + fh, cell.u1, cell.v1, rgba},
        CtRhiVertex{fx, fy + fh, cell.u0, cell.v1, rgba},
    };
    appendQuad(quad);
    penX += cell.advance > 0 ? cell.advance : cell.width;
    return true;
}

void CtRhiPaintBackend::drawText(const crisp::ui::CtPaintCmd& cmd,
                                 const CtRhiRect& scissor) noexcept {
    if (!m_glyphPipeline) {
        const std::uint32_t n = static_cast<std::uint32_t>(cmd.text.size());
        m_stats.glyphsSkipped += n;
        m_trace.record(CtRhiPhase::kGlyphSkipped, m_stats.frameSeq, n, 2u);
        return;
    }

    CtRhiRect textScissor = scissor;
    if (cmd.hasClip) {
        const crisp::ui::CtRect clip =
            crisp::ui::detail::CtPaintRaster::effectiveClip(
                cmd.clip, effectiveSurfaceRect(), true);
        if (clip.isEmpty()) {
            m_stats.glyphsSkipped +=
                static_cast<std::uint32_t>(
                    std::min<std::size_t>(cmd.text.size(), UINT32_MAX));
            return;
        }
        textScissor = CtRhiRect{clip.x, clip.y, clip.width, clip.height};
    }

    CtFontKey key;
    key.pixelSize = cmd.fontPixelSize;
    key.family = cmd.family;

    const std::uint32_t rgba = premultiply(cmd.color);
    int penX = cmd.origin.x;
    for (const char16_t cp : cmd.text)
        drawOneGlyph(key, cp, penX, cmd.origin.y, rgba, textScissor);
}

void CtRhiPaintBackend::beginFrameFor(const crisp::ui::CtRegion& damage) noexcept {
    // Per-frame counters reset; frameSeq only grows (section 7A). The trace
    // ring is NEVER cleared - it is a cross-frame timeline (section 7B).
    m_stats.frameSeq++;
    m_stats.drawCalls = 0;
    m_stats.vertices = 0;
    m_stats.batches = 0;
    m_stats.atlasHits = 0;
    m_stats.atlasMisses = 0;
    m_stats.glyphsSkipped = 0;
    m_vertexCount = 0;
    m_hasBatch = false;
    m_trace.record(CtRhiPhase::kFrameBegin, m_stats.frameSeq);

    (void)damage; // the scissor is derived by the caller
}

bool CtRhiPaintBackend::startDeviceFrame() noexcept {
    const CtRhiError beginErr = m_device.beginFrame(m_colorTarget.get());
    if (beginErr != CtRhiError::kOk) {
        // Do NOT call endFrame afterwards: that breaks the frame contract.
        m_stats.lastError = beginErr;
        m_frameFailed = true;
        m_trace.record(CtRhiPhase::kDegraded, m_stats.frameSeq,
                       static_cast<std::uint32_t>(beginErr));
        return false;
    }

    // Deferred atlas patches from the previous frame (section 5.2).
    const CtRhiError patchErr = m_atlas.uploadPatches(m_device);
    if (patchErr != CtRhiError::kOk) {
        m_stats.lastError = patchErr;
        m_frameFailed = true;
    }
    return true;
}

void CtRhiPaintBackend::endDeviceFrame() noexcept {
    const CtRhiError endErr = m_device.endFrame();
    if (endErr != CtRhiError::kOk) {
        m_stats.lastError = endErr;
        m_frameFailed = true;
        m_trace.record(CtRhiPhase::kDegraded, m_stats.frameSeq,
                       static_cast<std::uint32_t>(endErr));
    }
    m_trace.record(CtRhiPhase::kFrameEnd, m_stats.frameSeq);
}

void CtRhiPaintBackend::flush(const crisp::ui::CtRegion& damage) noexcept {
    // ct_paint_backend.h: flush/present must be UI-thread affined.
    if (!m_affinity.assertSameThread()) {
        m_stats.lastError = CtRhiError::kNotInitialized;
        return;
    }

    // The command array is valid only for THIS synchronous flush
    // (ct_paint_backend.h: "...and clear it after flush"). Clearing here -
    // and using a LOCAL - prevents a later flush from replaying a dangling
    // pointer.
    const crisp::ui::CtPaintCmd* const cmds = m_pendingCmds;
    const std::size_t count = m_pendingCount;
    m_pendingCmds = nullptr;
    m_pendingCount = 0;

    // J2: if any stage of the frame fails, present() must report failure so
    // CtBackingStore keeps the damage instead of clearing it.
    m_frameFailed = false;

    if (!m_ready) {
        m_stats.lastError = CtRhiError::kNotInitialized;
        m_frameFailed = true;
        return;
    }

    beginFrameFor(damage);

    const crisp::ui::CtRect& b = damage.bounds;
    const CtRhiRect scissor{b.x, b.y, b.width, b.height};

    if (!startDeviceFrame())
        return; // the frame contract forbids a compensating endFrame

    translateAndDraw(cmds, count, scissor);
    endDeviceFrame();
}

bool CtRhiPaintBackend::present(const crisp::ui::CtRect& rect) noexcept {
    if (!m_affinity.assertSameThread()) {
        m_stats.lastError = CtRhiError::kNotInitialized;
        return false;
    }
    if (!m_ready) {
        m_stats.lastError = CtRhiError::kNotInitialized;
        return false;
    }
    // A failed frame means the target does not hold this frame's content:
    // report failure so the caller keeps its damage and retries (J2).
    if (m_frameFailed)
        return false;
    // Blit the WHOLE target (rect is only a compositor hint), then present:
    // one place, one Present() call (sections 5.0 / RHI-D14).
    const CtRhiRect hint{rect.x, rect.y, rect.width, rect.height};
    const CtRhiError blitErr = m_device.blitColorTargetToBackbuffer(hint);
    if (blitErr != CtRhiError::kOk) {
        m_stats.lastError = blitErr;
        return false;
    }
    const CtRhiSurfaceId rawSurface = m_device.activeSurface();
    const std::uint32_t surfaceId =
        (rawSurface == kNoSurfaceId) ? 0u : rawSurface;
    const CtRhiError presentErr = m_device.present();
    if (presentErr != CtRhiError::kOk) {
        m_stats.lastError = presentErr;
        m_trace.record(CtRhiPhase::kPresentFailed, m_stats.frameSeq,
                       static_cast<std::uint32_t>(presentErr), surfaceId);
        return false;
    }
    m_trace.record(CtRhiPhase::kPresent, m_stats.frameSeq, surfaceId,
                   static_cast<std::uint32_t>(blitErr));
    return true;
}

bool CtRhiPaintBackend::fontMetrics(
    const crisp::ui::CtFont& font, const std::u16string_view& text,
    crisp::ui::CtPaintMetrics& out) const noexcept {
    CtFontKey key;
    key.pixelSize = font.pixelSize;
    key.family = font.family;

    CtRhiTextMetrics m;
    // The rasterizer is platform code and may throw; this method is noexcept,
    // so the exception MUST be contained here (section 4.5).
    try {
        if (!m_rasterizer.metrics(key, text, m))
            return false;
    } catch (...) {
        return false;
    }
    out.width = m.width;
    out.height = m.height;
    return true;
}

} // namespace crisp::rhi
