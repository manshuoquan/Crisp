// test_rhi_pixel_compare.cpp - end-to-end pixel comparison (crisp::rhi,
// RHI1a).
//
// The headline acceptance item (docs/ui/11-rhi-architecture.md section 11):
// the SAME solid-rect command stream through CtRhiPaintBackend + the
// CtRenderDeviceRef must produce exactly the same pixels as the existing CPU
// CtPaintBackendPixelBuffer. This is what ties "the vertex stream is correct"
// and "the reference rasterizer is correct" together - until now nothing did.
//
// Scope: opaque solid fills only (G1). Text, sub-opaque alpha and
// anti-aliasing are explicitly out of scope (section 1.3).
//
// Hand-written test doubles, no mock framework (project rule).

#include <cstddef>
#include <cstdint>
#include <vector>

#include "rhi/ct_glyph_rasterizer.h"
#include "rhi/ct_render_device_ref.h"
#include "rhi/ct_rhi_paint_backend.h"
#include "rhi/null/ct_render_device_null.h"

#include "ui/ct_paint_backend_pixel.h"
#include "ui/ct_paint_cmd.h"
#include "ui/ct_paint_types.h"
#include "ui/ct_painter.h"
#include "ui/ct_geometry.h"
#include "ui/ct_widget_base.h"

#include "rhi_alloc_tracking.h"
#include "test_harness.h"

using crisp::rhi::CtFontKey;
using crisp::rhi::CtGlyphBitmap;
using crisp::rhi::CtGlyphRasterizer;
using crisp::rhi::CtRenderDeviceNull;
using crisp::ui::CtSize;
using crisp::ui::CtPoint;
using crisp::rhi::CtRenderDeviceRef;
using crisp::rhi::CtRhiError;
using crisp::rhi::CtRhiPaintBackend;
using crisp::rhi::CtRhiSize;
using crisp::rhi::CtRhiTextMetrics;
using crisp::ui::CtColor;
using crisp::ui::CtPaintBackendPixelBuffer;
using crisp::ui::CtPaintCmd;
using crisp::ui::CtPaintCmdType;
using crisp::ui::CtPainter;
using crisp::ui::CtRect;
using crisp::ui::CtRegion;

namespace {

/// Deterministic metrics stub (no platform font API).
class StubRasterizer final : public CtGlyphRasterizer {
public:
    bool rasterize(const CtFontKey&, char16_t, CtGlyphBitmap&) override {
        return false; // text is out of scope for this comparison
    }
    bool metrics(const CtFontKey&, std::u16string_view text,
                 CtRhiTextMetrics& out) override {
        out.width = static_cast<int>(text.size()) * 8;
        out.height = 16;
        return true;
    }
};

CtPaintCmd fillCmd(int x, int y, int w, int h, CtColor c) {
    CtPaintCmd cmd;
    cmd.type = CtPaintCmdType::kFillRect;
    cmd.rect = CtRect{x, y, w, h};
    cmd.color = c;
    return cmd;
}

/// A small, deterministic solid-only "widget tree" command sequence: a
/// background plus a few opaque blocks, one of which extends past the
/// surface (clipping), and one drawn over another (painter's order).
std::vector<CtPaintCmd> solidTree() {
    return {
        fillCmd(0, 0, 64, 48, CtColor{240, 240, 240, 255}), // background
        fillCmd(4, 4, 20, 10, CtColor{200, 40, 40, 255}),   // red block
        fillCmd(30, 6, 16, 16, CtColor{40, 200, 40, 255}),  // green block
        fillCmd(10, 20, 40, 8, CtColor{40, 40, 200, 255}),  // blue bar
        fillCmd(50, 30, 40, 40, CtColor{90, 90, 90, 255}),  // clipped bottom-right
        fillCmd(12, 22, 8, 4, CtColor{255, 255, 255, 255}), // over the blue bar
    };
}

} // namespace

TEST_CASE(rhi_ref_matches_pixelbuffer_for_a_solid_tree)
{
    const CtSize size{64, 48};
    const std::vector<CtPaintCmd> cmds = solidTree();

    // --- baseline: the existing CPU backend ---
    CtPaintBackendPixelBuffer pixel(size);
    {
        CtPainter painter;
        EXPECT_TRUE(painter.begin(pixel));
        for (const CtPaintCmd& c : cmds) {
            // Record through the painter so the baseline follows the same
            // path a control would take.
            painter.fillRect(c.rect, c.color);
        }
        painter.end();
    }

    // --- candidate: RHI paint backend + CPU reference device ---
    CtRenderDeviceRef device(CtRhiSize{size.width, size.height});
    StubRasterizer raster;
    CtRhiPaintBackend rhi(device, raster, CtRhiSize{size.width, size.height});
    EXPECT_EQ(static_cast<int>(rhi.init()), static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(rhi.isReady());

    CtRegion damage;
    damage.bounds = CtRect{0, 0, size.width, size.height};
    rhi.submitCommands(cmds.data(), cmds.size());
    rhi.flush(damage);
    EXPECT_TRUE(rhi.present(CtRect{0, 0, size.width, size.height}));

    // --- compare every pixel ---
    const std::uint8_t* refPixels = device.pixels();
    EXPECT_TRUE(refPixels != nullptr);
    int mismatches = 0;
    int firstX = -1;
    int firstY = -1;
    for (int y = 0; y < size.height; ++y) {
        for (int x = 0; x < size.width; ++x) {
            const CtColor want = pixel.pixel(x, y);
            const std::size_t idx =
                (static_cast<std::size_t>(y) * static_cast<std::size_t>(size.width) +
                 static_cast<std::size_t>(x)) * 4u;
            const std::uint8_t* got = refPixels + idx;
            if (got[0] != want.r || got[1] != want.g || got[2] != want.b ||
                got[3] != want.a) {
                if (mismatches == 0) {
                    firstX = x;
                    firstY = y;
                }
                ++mismatches;
            }
        }
    }
    // Report the first mismatch position to make a failure actionable.
    if (mismatches != 0) {
        std::printf("first pixel mismatch at (%d,%d)\n", firstX, firstY);
    }
    EXPECT_EQ(mismatches, 0);
}

TEST_CASE(rhi_backend_frame_path_does_not_allocate)
{
    // G5: the per-frame path must not touch the heap. The ctor and init()
    // deliberately DO allocate (scratch, target, pipelines); only the steady
    // -state frame is required to be allocation-free.
    CtRenderDeviceRef device(CtRhiSize{64, 48});
    StubRasterizer raster;
    CtRhiPaintBackend rhi(device, raster, CtRhiSize{64, 48});
    EXPECT_EQ(static_cast<int>(rhi.init()), static_cast<int>(CtRhiError::kOk));

    std::vector<CtPaintCmd> cmds;
    cmds.reserve(1000);
    for (int i = 0; i < 1000; ++i)
        cmds.push_back(fillCmd(i % 60, i % 40, 2, 2, CtColor{10, 20, 30, 255}));

    CtRegion damage;
    damage.bounds = CtRect{0, 0, 64, 48};

    // Warm up: the first frame may lazily create internal state.
    rhi.submitCommands(cmds.data(), cmds.size());
    rhi.flush(damage);
    rhi.present(damage.bounds);

    const std::size_t before = rhiAllocCount().load(std::memory_order_relaxed);
    rhi.submitCommands(cmds.data(), cmds.size());
    rhi.flush(damage);
    rhi.present(damage.bounds);
    const std::size_t after = rhiAllocCount().load(std::memory_order_relaxed);

    EXPECT_EQ(after - before, 0u);
}

TEST_CASE(rhi_backend_mid_frame_segment_flush_keeps_every_vertex)
{
    // Section 5.3 invariant 5: when a segment fills up mid-frame the backend
    // must flush and continue WITHOUT losing vertices.
    CtRenderDeviceRef device(CtRhiSize{64, 64});
    StubRasterizer raster;
    CtRhiPaintBackend rhi(device, raster, CtRhiSize{64, 64});
    EXPECT_EQ(static_cast<int>(rhi.init()), static_cast<int>(CtRhiError::kOk));

    // Shrink the segment so the 10 quads below need several segments.
    rhi.setSegmentCapacityForTest(6 * 4); // 4 quads per segment

    std::vector<CtPaintCmd> cmds;
    for (int i = 0; i < 10; ++i)
        cmds.push_back(fillCmd(i, i, 4, 4, CtColor{1, 2, 3, 255}));

    CtRegion damage;
    damage.bounds = CtRect{0, 0, 64, 64};
    rhi.submitCommands(cmds.data(), cmds.size());
    rhi.flush(damage);

    // 10 quads at 4 per segment => 3 segments, all vertices accounted for.
    EXPECT_EQ(rhi.stats().vertices, 60u);
    EXPECT_EQ(rhi.stats().batches, 3u);
    EXPECT_EQ(rhi.stats().drawCalls, rhi.stats().batches);
}

TEST_CASE(rhi_backend_failed_segment_upload_fails_the_frame)
{
    // M1: a segment upload failure must make present() fail, otherwise the
    // hole in the persistent target is never repainted.
    crisp::rhi::CtRenderDeviceNull device(CtRhiSize{32, 32});
    StubRasterizer raster;
    CtRhiPaintBackend rhi(device, raster, CtRhiSize{32, 32});
    EXPECT_EQ(static_cast<int>(rhi.init()), static_cast<int>(CtRhiError::kOk));

    CtPaintCmd cmd = fillCmd(0, 0, 8, 8, CtColor{5, 5, 5, 255});
    device.failNextUploadVertices();
    rhi.submitCommands(&cmd, 1);
    CtRegion damage;
    damage.bounds = CtRect{0, 0, 32, 32};
    rhi.flush(damage);

    EXPECT_FALSE(rhi.present(CtRect{0, 0, 32, 32}));
    EXPECT_TRUE(rhi.stats().lastError != CtRhiError::kOk);
}

TEST_CASE(rhi_backend_counts_skipped_text)
{
    // RHI1b adds the glyph path; until then a text command must be COUNTED,
    // not silently dropped (otherwise the RHI1b counters start out lying).
    crisp::rhi::CtRenderDeviceNull device(CtRhiSize{32, 32});
    StubRasterizer raster;
    CtRhiPaintBackend rhi(device, raster, CtRhiSize{32, 32});
    EXPECT_EQ(static_cast<int>(rhi.init()), static_cast<int>(CtRhiError::kOk));

    CtPaintCmd text;
    text.type = CtPaintCmdType::kDrawText;
    text.origin = CtPoint{0, 0};
    text.color = CtColor{0, 0, 0, 255};
    text.text = u"hello";

    rhi.submitCommands(&text, 1);
    CtRegion damage;
    damage.bounds = CtRect{0, 0, 32, 32};
    rhi.flush(damage);

    EXPECT_EQ(rhi.stats().glyphsSkipped, 5u); // one per glyph, counted
}
