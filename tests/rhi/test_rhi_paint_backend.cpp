// test_rhi_paint_backend.cpp - RHI paint backend solid-path tests
// (crisp::rhi, RHI1a).
//
// Covers the translation contract (docs/ui/11-rhi-architecture.md sections
// 5.2 / 5.3 / 7A):
//   - N fillRects in one damage rect coalesce into ONE draw call;
//   - vertex count == 6 * quad count, corners exact, colour premultiplied;
//   - the scissor equals the damage rect;
//   - Stats count the frame without allocating per command;
//   - an inert backend reports a zero size and refuses present.
//
// Hand-written test doubles, no mock framework (project rule).

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "rhi/ct_glyph_rasterizer.h"
#include "rhi/ct_rhi_paint_backend.h"
#include "rhi/null/ct_render_device_null.h"

#include "ui/ct_paint_cmd.h"
#include "ui/ct_paint_types.h"

#include "test_harness.h"

using crisp::rhi::CtFontKey;
using crisp::rhi::CtGlyphBitmap;
using crisp::rhi::CtGlyphRasterizer;
using crisp::rhi::CtRhiError;
using crisp::rhi::CtRhiPaintBackend;
using crisp::rhi::CtRhiSize;
using crisp::rhi::CtRhiTextMetrics;
using crisp::rhi::CtRenderDeviceNull;
using crisp::ui::CtColor;
using crisp::ui::CtPaintCmd;
using crisp::ui::CtPaintCmdType;
using crisp::ui::CtPaintMetrics;
using crisp::ui::CtPoint;
using crisp::ui::CtRect;
using crisp::ui::CtRegion;

namespace {

/// A deterministic rasterizer stub (no platform font API).
class StubRasterizer final : public CtGlyphRasterizer {
public:
    bool rasterize(const CtFontKey&, char16_t, CtGlyphBitmap& out) override {
        out.width = 8;
        out.height = 8;
        out.bearingX = 0;
        out.bearingY = 8;
        out.advance = 8;
        out.coverage = m_coverage;
        return true;
    }
    bool metrics(const CtFontKey&, std::u16string_view text,
                 CtRhiTextMetrics& out) override {
        out.width = static_cast<int>(text.size()) * 8;
        out.height = 16;
        return true;
    }

private:
    std::uint8_t m_coverage[64]{};
};

/// One filled-rect command.
CtPaintCmd fillCmd(int x, int y, int w, int h, CtColor c) {
    CtPaintCmd cmd;
    cmd.type = CtPaintCmdType::kFillRect;
    cmd.rect = CtRect{x, y, w, h};
    cmd.color = c;
    return cmd;
}

CtRegion damage(int x, int y, int w, int h) {
    CtRegion r;
    r.bounds = CtRect{x, y, w, h};
    return r;
}

} // namespace

TEST_CASE(rhi_backend_ctor_allocates_nothing_and_starts_inert)
{
    CtRenderDeviceNull dev(CtRhiSize{64, 64});
    StubRasterizer raster;

    CtRhiPaintBackend backend(dev, raster, CtRhiSize{64, 64});
    // Not initialised yet: the painter must refuse the session.
    EXPECT_FALSE(backend.isReady());
    EXPECT_EQ(backend.size().width, 0);
    EXPECT_EQ(backend.size().height, 0);
    EXPECT_FALSE(backend.present(CtRect{0, 0, 64, 64}));
}

TEST_CASE(rhi_backend_init_makes_it_ready)
{
    CtRenderDeviceNull dev(CtRhiSize{64, 48});
    StubRasterizer raster;

    CtRhiPaintBackend backend(dev, raster, CtRhiSize{64, 48});
    EXPECT_EQ(static_cast<int>(backend.init()),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(backend.init()), static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(backend.isReady());
    EXPECT_EQ(backend.size().width, 64);
    EXPECT_EQ(backend.size().height, 48);
    EXPECT_TRUE(backend.colorTarget() != nullptr);
}

TEST_CASE(rhi_backend_many_fill_rects_become_one_draw_call)
{
    // The batching contract: 1000 solid fills inside one damage rect must
    // produce exactly ONE draw call and 6000 vertices.
    CtRenderDeviceNull dev(CtRhiSize{200, 200});
    StubRasterizer raster;
    CtRhiPaintBackend backend(dev, raster, CtRhiSize{200, 200});
    EXPECT_EQ(static_cast<int>(backend.init()), static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(backend.isReady());

    std::vector<CtPaintCmd> cmds;
    cmds.reserve(1000);
    for (int i = 0; i < 1000; ++i)
        cmds.push_back(fillCmd(i % 100, i / 100, 2, 2, CtColor{255, 0, 0, 255}));

    backend.submitCommands(cmds.data(), cmds.size());
    backend.flush(damage(0, 0, 200, 200));

    std::size_t ndraws = 0;
    dev.capturedDraws(ndraws);
    EXPECT_EQ(ndraws, 1u); // ONE draw call
    EXPECT_EQ(backend.stats().drawCalls, 1u);
    EXPECT_EQ(backend.stats().vertices, 6000u);
    EXPECT_EQ(backend.stats().batches, 1u);
    EXPECT_EQ(backend.stats().frameSeq, 1u);
}

TEST_CASE(rhi_backend_vertices_are_exact_and_premultiplied)
{
    CtRenderDeviceNull dev(CtRhiSize{64, 64});
    StubRasterizer raster;
    CtRhiPaintBackend backend(dev, raster, CtRhiSize{64, 64});
    EXPECT_EQ(static_cast<int>(backend.init()), static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(backend.isReady());

    // 50% alpha red: premultiplied = (128, 0, 0, 128).
    CtColor halfRed{255, 0, 0, 128};
    CtPaintCmd cmd = fillCmd(10, 20, 5, 6, halfRed);
    backend.submitCommands(&cmd, 1);
    backend.flush(damage(0, 0, 64, 64));

    std::uint32_t n = 0;
    const auto* verts = dev.capturedVertices(n);
    EXPECT_EQ(n, 6u);
    EXPECT_TRUE(verts != nullptr);

    // Corner geometry (half-open, no half-pixel shift).
    EXPECT_EQ(verts[0].x, 10.0f);
    EXPECT_EQ(verts[0].y, 20.0f);
    EXPECT_EQ(verts[1].x, 15.0f); // x + w
    EXPECT_EQ(verts[2].y, 26.0f); // y + h

    // Premultiplied colour: 255*128/255 = 128.
    const std::uint32_t rgba = verts[0].rgba;
    EXPECT_EQ(rgba & 0xFFu, 128u);          // R
    EXPECT_EQ((rgba >> 8) & 0xFFu, 0u);     // G
    EXPECT_EQ((rgba >> 24) & 0xFFu, 128u);  // A
    // Solid path: UVs unused.
    EXPECT_EQ(verts[0].u, 0.0f);
}

TEST_CASE(rhi_backend_scissor_is_the_damage_rect)
{
    CtRenderDeviceNull dev(CtRhiSize{64, 64});
    StubRasterizer raster;
    CtRhiPaintBackend backend(dev, raster, CtRhiSize{64, 64});
    EXPECT_EQ(static_cast<int>(backend.init()), static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(backend.isReady());

    CtPaintCmd cmd = fillCmd(0, 0, 64, 64, CtColor{0, 255, 0, 255});
    backend.submitCommands(&cmd, 1);
    backend.flush(damage(8, 8, 16, 16));

    std::size_t nd = 0;
    const auto* draws = dev.capturedDraws(nd);
    EXPECT_EQ(nd, 1u);
    EXPECT_TRUE(draws != nullptr);
    EXPECT_EQ(draws[0].scissor.x, 8);
    EXPECT_EQ(draws[0].scissor.y, 8);
    EXPECT_EQ(draws[0].scissor.width, 16);
    EXPECT_EQ(draws[0].scissor.height, 16);
}

TEST_CASE(rhi_backend_present_blits_the_whole_target)
{
    CtRenderDeviceNull dev(CtRhiSize{32, 32});
    StubRasterizer raster;
    CtRhiPaintBackend backend(dev, raster, CtRhiSize{32, 32});
    EXPECT_EQ(static_cast<int>(backend.init()), static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(backend.isReady());

    CtPaintCmd cmd = fillCmd(0, 0, 4, 4, CtColor{1, 2, 3, 255});
    backend.submitCommands(&cmd, 1);
    backend.flush(damage(0, 0, 4, 4));
    EXPECT_TRUE(backend.present(CtRect{0, 0, 4, 4}));

    // One blit + one present, with the damage rect as the compositor hint.
    EXPECT_EQ(dev.blitCount(), 1u);
    EXPECT_EQ(dev.presentCount(), 1u);
    EXPECT_EQ(dev.lastBlitDirtyHint().width, 4);
}

TEST_CASE(rhi_backend_present_failure_is_observable)
{
    // J2 needs the false return so CtBackingStore keeps the damage.
    CtRenderDeviceNull dev(CtRhiSize{16, 16});
    StubRasterizer raster;
    CtRhiPaintBackend backend(dev, raster, CtRhiSize{16, 16});
    EXPECT_EQ(static_cast<int>(backend.init()), static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(backend.isReady());

    dev.failNextPresent();
    EXPECT_FALSE(backend.present(CtRect{0, 0, 16, 16}));
    EXPECT_EQ(static_cast<int>(backend.stats().lastError),
              static_cast<int>(CtRhiError::kSwapChainFailure));
    // Retry succeeds (idempotent).
    EXPECT_TRUE(backend.present(CtRect{0, 0, 16, 16}));
}

TEST_CASE(rhi_backend_begin_frame_failure_skips_the_frame)
{
    CtRenderDeviceNull dev(CtRhiSize{16, 16});
    StubRasterizer raster;
    CtRhiPaintBackend backend(dev, raster, CtRhiSize{16, 16});
    EXPECT_EQ(static_cast<int>(backend.init()), static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(backend.isReady());

    CtPaintCmd cmd = fillCmd(0, 0, 4, 4, CtColor{9, 9, 9, 255});
    backend.submitCommands(&cmd, 1);
    dev.failNextBeginFrame();
    backend.flush(damage(0, 0, 16, 16));

    // No endFrame was issued (the frame contract forbids a compensating call).
    EXPECT_EQ(dev.beginFrameCount(), 0u);
    EXPECT_EQ(dev.endFrameCount(), 0u);
    EXPECT_EQ(backend.stats().drawCalls, 0u);
    EXPECT_EQ(static_cast<int>(backend.stats().lastError),
              static_cast<int>(CtRhiError::kDeviceCreationFailed));
}

TEST_CASE(rhi_backend_font_metrics_go_through_the_rasterizer)
{
    CtRenderDeviceNull dev(CtRhiSize{16, 16});
    StubRasterizer raster;
    CtRhiPaintBackend backend(dev, raster, CtRhiSize{16, 16});
    EXPECT_EQ(static_cast<int>(backend.init()), static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(backend.isReady());

    crisp::ui::CtFont font;
    CtPaintMetrics out;
    const std::u16string text = u"abc";
    EXPECT_TRUE(backend.fontMetrics(font, text, out));
    EXPECT_EQ(out.width, 24); // 3 chars x 8
    EXPECT_EQ(out.height, 16);
}

TEST_CASE(rhi_backend_resize_before_init_is_deferred)
{
    CtRenderDeviceNull dev(CtRhiSize{16, 16});
    StubRasterizer raster;
    CtRhiPaintBackend backend(dev, raster, CtRhiSize{16, 16});

    // Recorded, not applied (no target exists yet).
    EXPECT_EQ(static_cast<int>(backend.resizeSurface(40, 30)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_FALSE(backend.isReady());

    EXPECT_EQ(static_cast<int>(backend.init()), static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(backend.isReady());
    // init() used the pending size.
    EXPECT_EQ(backend.size().width, 40);
    EXPECT_EQ(backend.size().height, 30);
    EXPECT_EQ(backend.colorTarget()->desc().width, 40);
}

TEST_CASE(rhi_backend_flush_is_single_use)
{
    // Audit M2: the command array is valid only for the synchronous flush.
    // A second flush without a fresh submitCommands must draw NOTHING (the
    // earlier code kept the pointer and replayed it).
    CtRenderDeviceNull dev(CtRhiSize{64, 64});
    StubRasterizer raster;
    CtRhiPaintBackend backend(dev, raster, CtRhiSize{64, 64});
    EXPECT_EQ(static_cast<int>(backend.init()), static_cast<int>(CtRhiError::kOk));

    CtPaintCmd cmd = fillCmd(0, 0, 8, 8, CtColor{255, 255, 255, 255});
    backend.submitCommands(&cmd, 1);
    backend.flush(damage(0, 0, 64, 64));
    const std::uint32_t afterFirst = backend.stats().drawCalls;
    EXPECT_EQ(afterFirst, 1u);

    backend.flush(damage(0, 0, 64, 64)); // no submit in between
    EXPECT_EQ(backend.stats().drawCalls, 0u); // nothing replayed
}

TEST_CASE(rhi_backend_failed_frame_makes_present_fail)
{
    // Audit M3 / J2: if the frame failed, present() must report failure so
    // CtBackingStore keeps the damage instead of marking it painted.
    CtRenderDeviceNull dev(CtRhiSize{32, 32});
    StubRasterizer raster;
    CtRhiPaintBackend backend(dev, raster, CtRhiSize{32, 32});
    EXPECT_EQ(static_cast<int>(backend.init()), static_cast<int>(CtRhiError::kOk));

    CtPaintCmd cmd = fillCmd(0, 0, 8, 8, CtColor{1, 1, 1, 255});
    backend.submitCommands(&cmd, 1);
    dev.failNextBeginFrame();
    backend.flush(damage(0, 0, 32, 32));
    EXPECT_FALSE(backend.present(CtRect{0, 0, 32, 32}));

    // A clean frame restores normal behaviour.
    backend.submitCommands(&cmd, 1);
    backend.flush(damage(0, 0, 32, 32));
    EXPECT_TRUE(backend.present(CtRect{0, 0, 32, 32}));
}

TEST_CASE(rhi_backend_last_error_persists_across_a_good_frame)
{
    // Section 7A: lastError is NOT reset by flush; it reports the most recent
    // failure until a new failure replaces it.
    CtRenderDeviceNull dev(CtRhiSize{16, 16});
    StubRasterizer raster;
    CtRhiPaintBackend backend(dev, raster, CtRhiSize{16, 16});
    EXPECT_EQ(static_cast<int>(backend.init()), static_cast<int>(CtRhiError::kOk));

    dev.failNextPresent();
    EXPECT_FALSE(backend.present(CtRect{0, 0, 16, 16}));
    const CtRhiError afterFailure = backend.stats().lastError;
    EXPECT_TRUE(afterFailure != CtRhiError::kOk);

    CtPaintCmd cmd = fillCmd(0, 0, 4, 4, CtColor{0, 0, 0, 255});
    backend.submitCommands(&cmd, 1);
    backend.flush(damage(0, 0, 16, 16)); // a good frame
    EXPECT_EQ(static_cast<int>(backend.stats().lastError),
              static_cast<int>(afterFailure)); // still the old error
}

TEST_CASE(rhi_backend_trace_records_the_frame_timeline)
{
    // Section 7B: the ring is a cross-frame timeline. It must record the
    // frame phases and must NOT be cleared by a later flush.
    CtRenderDeviceNull dev(CtRhiSize{32, 32});
    StubRasterizer raster;
    CtRhiPaintBackend backend(dev, raster, CtRhiSize{32, 32});
    EXPECT_EQ(static_cast<int>(backend.init()), static_cast<int>(CtRhiError::kOk));

    CtPaintCmd cmd = fillCmd(0, 0, 4, 4, CtColor{255, 255, 255, 255});
    backend.submitCommands(&cmd, 1);
    backend.flush(damage(0, 0, 32, 32));
    backend.present(CtRect{0, 0, 32, 32});

    const std::size_t afterFirst = backend.trace().size();
    EXPECT_TRUE(afterFirst >= 3u); // FrameBegin + BatchFlush + FrameEnd(+Present)

    // A second frame APPENDS; the timeline is not reset.
    backend.submitCommands(&cmd, 1);
    backend.flush(damage(0, 0, 32, 32));
    EXPECT_TRUE(backend.trace().size() > afterFirst);

    // The recorded phases include the frame boundaries and a batch flush.
    std::vector<crisp::rhi::CtRhiTraceRecord> recs(64);
    const std::size_t n = backend.trace().copyOut(recs.data(), recs.size());
    bool sawBegin = false, sawEnd = false, sawBatch = false, sawPresent = false;
    for (std::size_t i = 0; i < n; ++i) {
        switch (recs[i].phase) {
        case crisp::rhi::CtRhiPhase::kFrameBegin: sawBegin = true; break;
        case crisp::rhi::CtRhiPhase::kFrameEnd: sawEnd = true; break;
        case crisp::rhi::CtRhiPhase::kBatchFlush: sawBatch = true; break;
        case crisp::rhi::CtRhiPhase::kPresent: sawPresent = true; break;
        default: break;
        }
    }
    EXPECT_TRUE(sawBegin);
    EXPECT_TRUE(sawEnd);
    EXPECT_TRUE(sawBatch);
    EXPECT_TRUE(sawPresent);
}

TEST_CASE(rhi_backend_trace_records_a_degraded_frame)
{
    CtRenderDeviceNull dev(CtRhiSize{16, 16});
    StubRasterizer raster;
    CtRhiPaintBackend backend(dev, raster, CtRhiSize{16, 16});
    EXPECT_EQ(static_cast<int>(backend.init()), static_cast<int>(CtRhiError::kOk));

    CtPaintCmd cmd = fillCmd(0, 0, 4, 4, CtColor{1, 1, 1, 255});
    backend.submitCommands(&cmd, 1);
    dev.failNextBeginFrame();
    backend.flush(damage(0, 0, 16, 16));

    std::vector<crisp::rhi::CtRhiTraceRecord> recs(32);
    const std::size_t n = backend.trace().copyOut(recs.data(), recs.size());
    bool sawDegraded = false;
    for (std::size_t i = 0; i < n; ++i)
        if (recs[i].phase == crisp::rhi::CtRhiPhase::kDegraded)
            sawDegraded = true;
    EXPECT_TRUE(sawDegraded);
}
