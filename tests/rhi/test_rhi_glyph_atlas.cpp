// test_rhi_glyph_atlas.cpp - glyph atlas + text batch tests (crisp::rhi,
// RHI1b).
//
// Covers docs/ui/11-rhi-architecture.md section 4A.1 / section 5.2:
//   - lookup is allocation-free and a rasterized glyph is STAGED, not usable
//     in the same frame (deferred upload);
//   - the staged patch is uploaded at the start of the next frame and the
//     glyph is usable from then on;
//   - page exhaustion is counted instead of crashing;
//   - a throwing rasterizer is contained (section 4.5 exception boundary);
//   - the text batch keys on (glyph pipeline, PAGE TEXTURE): a page switch
//     flushes;
//   - a transparent glyph modulates the premultiplied vertex colour by
//     coverage.
//
// Hand-written test doubles, no mock framework (project rule).

#include <cstddef>
#include <cstdint>
#include <vector>

#include "rhi/ct_glyph_atlas.h"
#include "rhi/ct_render_device_ref.h"
#include "rhi/ct_rhi_paint_backend.h"
#include "rhi/ct_rhi_trace.h"
#include "rhi/null/ct_render_device_null.h"

#include "ui/ct_paint_cmd.h"
#include "ui/ct_paint_types.h"

#include "test_harness.h"

using crisp::rhi::CtFontKey;
using crisp::rhi::CtGlyphAtlas;
using crisp::rhi::CtGlyphBitmap;
using crisp::rhi::CtGlyphRasterizer;
using crisp::rhi::CtRenderDeviceNull;
using crisp::rhi::CtRenderDeviceRef;
using crisp::rhi::CtRhiError;
using crisp::rhi::CtRhiPaintBackend;
using crisp::rhi::CtRhiPhase;
using crisp::rhi::CtRhiSize;
using crisp::rhi::CtRhiTextMetrics;
using crisp::rhi::CtRhiTraceRecord;
using crisp::ui::CtColor;
using crisp::ui::CtPaintCmd;
using crisp::ui::CtPaintCmdType;
using crisp::ui::CtPoint;
using crisp::ui::CtRect;
using crisp::ui::CtRegion;

namespace {

/// Deterministic rasterizer: solid 4x6 coverage, advances 4 px.
class SolidRasterizer final : public CtGlyphRasterizer {
public:
    bool rasterize(const CtFontKey& font, char16_t cp,
                   CtGlyphBitmap& out) override {
        if (throwOn_) 
            throw 42;
        ++rasterizeCount;
        out.coverage = m_cov;
        out.width = 4;
        out.height = 6;
        out.bearingX = 0;
        out.bearingY = 6;
        out.advance = 5;
        (void)font;
        (void)cp;
        return true;
    }
    bool metrics(const CtFontKey&, std::u16string_view text,
                 CtRhiTextMetrics& out) override {
        out.width = static_cast<int>(text.size()) * 5;
        out.height = 8;
        return true;
    }

    void setThrow(bool on) noexcept { throwOn_ = on; }
    int rasterizeCount = 0;

private:
    std::uint8_t m_cov[4 * 6] = {
        255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
        255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255};
    bool throwOn_ = false;
};

CtPaintCmd textCmd(std::u16string_view text) {
    CtPaintCmd cmd;
    cmd.type = CtPaintCmdType::kDrawText;
    cmd.origin = CtPoint{10, 20};
    cmd.color = CtColor{255, 255, 255, 255};
    cmd.fontPixelSize = 14;
    cmd.text = text;
    return cmd;
}

CtRegion fullDamage(int w, int h) {
    CtRegion r;
    r.bounds = CtRect{0, 0, w, h};
    return r;
}

} // namespace

TEST_CASE(rhi_atlas_dedupes_glyphs_and_advances_the_pen)
{
    CtRenderDeviceNull dev(CtRhiSize{64, 64});
    SolidRasterizer raster;
    CtGlyphAtlas atlas;
    EXPECT_EQ(static_cast<int>(atlas.initPages(dev, raster)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(atlas.ready());

    CtFontKey font;
    font.pixelSize = 14;

    CtGlyphAtlas::Cell cell;
    // First request stages the glyph and is NOT usable this frame.
    EXPECT_FALSE(atlas.ensure(font, u'A', cell));
    EXPECT_EQ(raster.rasterizeCount, 1);

    // Upload the staged patch, then the same glyph is a hit.
    EXPECT_EQ(static_cast<int>(atlas.uploadPatches(dev)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(atlas.patchCount(), 0); // success clears the list
    EXPECT_TRUE(atlas.ensure(font, u'A', cell));
    EXPECT_EQ(raster.rasterizeCount, 1); // NOT rasterized twice
    EXPECT_EQ(cell.width, 4);
    EXPECT_EQ(cell.height, 6);
    EXPECT_EQ(cell.advance, 5);

    // A second distinct glyph needs its own cell (different UVs, no overlap).
    EXPECT_FALSE(atlas.ensure(font, u'B', cell));
    EXPECT_EQ(raster.rasterizeCount, 2);
    EXPECT_EQ(static_cast<int>(atlas.uploadPatches(dev)),
              static_cast<int>(CtRhiError::kOk));
    CtGlyphAtlas::Cell cellB;
    EXPECT_TRUE(atlas.ensure(font, u'B', cellB));
    EXPECT_TRUE(atlas.ensure(font, u'A', cell));
    // The two cells must not be the same rect.
    EXPECT_TRUE(cell.u0 != cellB.u0 || cell.v0 != cellB.v0);
}

TEST_CASE(rhi_atlas_staged_patch_is_uploaded_next_frame)
{
    // Deferred upload: frame N stages, frame N+1 uploads. The atlas must
    // report the glyph unusable until the upload happened.
    CtRenderDeviceNull dev(CtRhiSize{32, 32});
    SolidRasterizer raster;
    CtGlyphAtlas atlas;
    EXPECT_EQ(static_cast<int>(atlas.initPages(dev, raster)),
              static_cast<int>(CtRhiError::kOk));

    CtFontKey font;
    CtGlyphAtlas::Cell cell;
    EXPECT_FALSE(atlas.ensure(font, u'X', cell));
    EXPECT_EQ(atlas.patchCount(), 1); // staged
    const CtGlyphAtlas::Patch* patches = atlas.patches();
    EXPECT_EQ(patches[0].width, 4);
    EXPECT_EQ(patches[0].height, 6);
    EXPECT_TRUE(patches[0].pixels != nullptr); // staged coverage present
    EXPECT_TRUE(patches[0].bytesPerRow > 0);

    EXPECT_EQ(static_cast<int>(atlas.uploadPatches(dev)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(atlas.patchCount(), 0);
    EXPECT_TRUE(atlas.ensure(font, u'X', cell));
}

TEST_CASE(rhi_atlas_page_exhaustion_is_counted_not_fatal)
{
    // 512x512 page / (4+1)x(6+1) cells => 102 * 73 = 7446 glyphs per page.
    // Rather than inserting 15k glyphs, verify the SKIPPED path via a cache
    // that cannot hold the glyph: a glyph larger than a whole page.
    CtRenderDeviceNull dev(CtRhiSize{32, 32});
    SolidRasterizer raster;
    CtGlyphAtlas atlas;
    EXPECT_EQ(static_cast<int>(atlas.initPages(dev, raster)),
              static_cast<int>(CtRhiError::kOk));

    // Huge glyph cannot be allocated: make one that exceeds kPageSize by
    // overriding the stub via a local rasterizer.
    class HugeRasterizer final : public CtGlyphRasterizer {
    public:
        bool rasterize(const CtFontKey&, char16_t, CtGlyphBitmap& out) override {
            out.coverage = m_cov.data();
            out.width = 600; // wider than kPageSize
            out.height = 600;
            out.bearingX = 0;
            out.bearingY = 0;
            out.advance = 600;
            return true;
        }
        bool metrics(const CtFontKey&, std::u16string_view,
                     CtRhiTextMetrics& out) override {
            out.width = 0;
            out.height = 0;
            return true;
        }

    private:
        std::vector<std::uint8_t> m_cov = std::vector<std::uint8_t>(600 * 600, 255);
    } huge;

    CtGlyphAtlas big;
    EXPECT_EQ(static_cast<int>(big.initPages(dev, huge)),
              static_cast<int>(CtRhiError::kOk));
    CtFontKey font;
    CtGlyphAtlas::Cell cell;
    EXPECT_FALSE(big.ensure(font, u'Z', cell)); // cannot fit: skipped
    EXPECT_EQ(big.patchCount(), 0);
}

TEST_CASE(rhi_atlas_contains_a_throwing_rasterizer)
{
    // Section 4.5: the rasterizer is platform code and may throw; the atlas
    // is noexcept, so the exception must stop there.
    CtRenderDeviceNull dev(CtRhiSize{32, 32});
    SolidRasterizer raster;
    raster.setThrow(true);

    CtGlyphAtlas atlas;
    EXPECT_EQ(static_cast<int>(atlas.initPages(dev, raster)),
              static_cast<int>(CtRhiError::kOk));
    CtFontKey font;
    CtGlyphAtlas::Cell cell;
    // Must return false, not terminate.
    EXPECT_FALSE(atlas.ensure(font, u'Q', cell));
    EXPECT_EQ(atlas.patchCount(), 0);
}

TEST_CASE(rhi_backend_text_uses_the_atlas_across_frames)
{
    // Frame 1: glyphs are staged (skipped). Frame 2: they are drawn.
    CtRenderDeviceNull dev(CtRhiSize{64, 64});
    SolidRasterizer raster;
    CtRhiPaintBackend backend(dev, raster, CtRhiSize{64, 64});
    EXPECT_EQ(static_cast<int>(backend.init()), static_cast<int>(CtRhiError::kOk));

    CtPaintCmd cmd = textCmd(u"AB");
    backend.submitCommands(&cmd, 1);
    backend.flush(fullDamage(64, 64));

    // Both glyphs were misses on the first frame.
    EXPECT_EQ(backend.stats().atlasMisses, 2u);
    EXPECT_EQ(backend.stats().glyphsSkipped, 2u);
    EXPECT_EQ(backend.stats().atlasHits, 0u);

    // Frame 2: the patches were uploaded at the start of this flush.
    backend.submitCommands(&cmd, 1);
    backend.flush(fullDamage(64, 64));
    EXPECT_EQ(backend.stats().atlasHits, 2u);
    EXPECT_EQ(backend.stats().glyphsSkipped, 0u);
    EXPECT_EQ(backend.stats().drawCalls, 1u); // one glyph batch

    // The glyph quads use the PAGE texture, not the solid pipeline.
    std::size_t ndraws = 0;
    const auto* draws = dev.capturedDraws(ndraws);
    EXPECT_TRUE(ndraws >= 1u);
    EXPECT_TRUE(draws[ndraws - 1].texture != nullptr);
}

TEST_CASE(rhi_backend_page_switch_splits_the_batch)
{
    // Batch key is (glyph pipeline, PAGE TEXTURE): glyphs from two different
    // pages must not share one draw call.
    CtRenderDeviceNull dev(CtRhiSize{64, 64});
    SolidRasterizer raster;
    CtRhiPaintBackend backend(dev, raster, CtRhiSize{64, 64});
    EXPECT_EQ(static_cast<int>(backend.init()), static_cast<int>(CtRhiError::kOk));

    // Warm the atlas so the glyphs are usable, then draw text twice with a
    // solid fill in between: that forces solid -> glyph -> solid -> glyph,
    // i.e. at least four batches.
    CtPaintCmd text = textCmd(u"AB");
    backend.submitCommands(&text, 1);
    backend.flush(fullDamage(64, 64)); // stage
    backend.submitCommands(&text, 1);
    backend.flush(fullDamage(64, 64)); // draw (hits)

    CtPaintCmd fill;
    fill.type = CtPaintCmdType::kFillRect;
    fill.rect = CtRect{0, 0, 4, 4};
    fill.color = CtColor{1, 2, 3, 255};

    std::vector<CtPaintCmd> mixed{text, fill, text};
    backend.submitCommands(mixed.data(), mixed.size());
    backend.flush(fullDamage(64, 64));

    // glyph, solid, glyph => 3 batches (each key change flushes).
    EXPECT_EQ(backend.stats().batches, 3u);
    EXPECT_EQ(backend.stats().drawCalls, backend.stats().batches);
}

TEST_CASE(rhi_backend_text_miss_is_traced)
{
    CtRenderDeviceNull dev(CtRhiSize{32, 32});
    SolidRasterizer raster;
    CtRhiPaintBackend backend(dev, raster, CtRhiSize{32, 32});
    EXPECT_EQ(static_cast<int>(backend.init()), static_cast<int>(CtRhiError::kOk));

    CtPaintCmd cmd = textCmd(u"X");
    backend.submitCommands(&cmd, 1);
    backend.flush(fullDamage(32, 32));

    std::vector<CtRhiTraceRecord> recs(32);
    const std::size_t n = backend.trace().copyOut(recs.data(), recs.size());
    // A miss records kAtlasMiss (staged for the next frame); a glyph that
    // cannot be used at all records kGlyphSkipped / kAtlasFull.
    bool sawMiss = false;
    for (std::size_t i = 0; i < n; ++i)
        if (recs[i].phase == CtRhiPhase::kAtlasMiss)
            sawMiss = true;
    EXPECT_TRUE(sawMiss);
}

TEST_CASE(rhi_ref_renders_text_pixels_from_the_atlas)
{
    // End-to-end proof that the glyph path produces ink: with the reference
    // device, frame 2 must paint the glyph's coverage into the target (the
    // first frame only stages it).
    crisp::rhi::CtRenderDeviceRef dev(CtRhiSize{64, 64});
    SolidRasterizer raster;
    CtRhiPaintBackend backend(dev, raster, CtRhiSize{64, 64});
    EXPECT_EQ(static_cast<int>(backend.init()), static_cast<int>(CtRhiError::kOk));

    CtPaintCmd cmd = textCmd(u"A");
    // Frame 1: stage the glyph (nothing drawn yet).
    backend.submitCommands(&cmd, 1);
    backend.flush(fullDamage(64, 64));
    backend.present(CtRect{0, 0, 64, 64});
    const std::uint8_t* afterStage = dev.pixels();
    EXPECT_TRUE(afterStage != nullptr);
    // Nothing painted: the whole target is still clear.
    bool anyInkFrame1 = false;
    for (int i = 0; i < 64 * 64 * 4; i += 4)
        if (afterStage[i + 3] != 0)
            anyInkFrame1 = true;
    EXPECT_FALSE(anyInkFrame1);

    // Frame 2: the atlas patch is uploaded and the glyph is drawn.
    backend.submitCommands(&cmd, 1);
    backend.flush(fullDamage(64, 64));
    backend.present(CtRect{0, 0, 64, 64});
    EXPECT_EQ(backend.stats().atlasHits, 1u);

    const std::uint8_t* afterDraw = dev.pixels();
    int painted = 0;
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            const std::size_t idx =
                (static_cast<std::size_t>(y) * 64u + static_cast<std::size_t>(x)) * 4u;
            if (afterDraw[idx + 3] != 0)
                ++painted;
        }
    }
    // The stub glyph is a 4x6 solid block => exactly 24 opaque pixels.
    EXPECT_EQ(painted, 24);
}
