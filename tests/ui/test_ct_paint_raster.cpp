// Unit tests: UI8 W1-a shared integer rasterizer and geometry commands.
//
// Covers: exact integer ellipse predicate, symmetric scanline spans,
// Bresenham thick-line square caps, record-time cmd.clip with clipSet
// semantics, damage covering painted pixels, common command budget
// admission, and hot-path zero heap allocation for drawLine/fillEllipse.
//
// Hand-written test doubles only (no mock framework).

#include <climits>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "event/ct_thread_affinity.h"
#include "ui/ct_paint_backend.h"
#include "ui/ct_paint_backend_pixel.h"
#include "ui/ct_paint_raster.h"
#include "ui/ct_painter.h"

#include "alloc_tracking.h"
#include "test_harness.h"

using crisp::ui::CtColor;
using crisp::ui::CtPaintBackend;
using crisp::ui::CtPaintBackendPixelBuffer;
using crisp::ui::CtPaintCmd;
using crisp::ui::CtPaintCmdType;
using crisp::ui::CtPaintMetrics;
using crisp::ui::CtPainter;
using crisp::ui::CtPoint;
using crisp::ui::CtRect;
using crisp::ui::CtRegion;
using crisp::ui::CtSize;
using crisp::ui::detail::CtPaintRaster;

namespace {

/// Test double that records the submitted command batch and damage rect.
class CtRecordingBackend final : public CtPaintBackend {
public:
    explicit CtRecordingBackend(const CtSize& size) : m_size(size) {}

    CtSize size() const noexcept override {
        return m_affinity.assertSameThread() ? m_size : CtSize{};
    }

    void submitCommands(const CtPaintCmd* cmds,
                        std::size_t count) noexcept override {
        m_cmds.assign(cmds, cmds + count);
    }

    void flush(const CtRegion& damage) noexcept override {
        m_damage = damage;
    }
    bool present(const CtRect&) noexcept override { return true; }
    bool fontMetrics(const crisp::ui::CtFont&, const std::u16string_view&,
                     CtPaintMetrics&) const noexcept override {
        return false;
    }

    const std::vector<CtPaintCmd>& commands() const noexcept {
        return m_cmds;
    }
    CtRegion damage() const noexcept { return m_damage; }

private:
    CtSize m_size;
    std::vector<CtPaintCmd> m_cmds;
    CtRegion m_damage;
    crisp::event::CtThreadAffinity m_affinity;
};

/// Independent exact ellipse predicate (doubled-center integer form).
bool insideExactEllipse(int x, int y, const CtRect& r) noexcept {
    const std::int64_t w = r.width;
    const std::int64_t h = r.height;
    const std::int64_t dx = 2 * static_cast<std::int64_t>(x) + 1 -
                            (2 * static_cast<std::int64_t>(r.x) + w);
    const std::int64_t dy = 2 * static_cast<std::int64_t>(y) + 1 -
                            (2 * static_cast<std::int64_t>(r.y) + h);
    return dx * dx * h * h + dy * dy * w * w <= w * w * h * h;
}

TEST_CASE(raster_ellipse_spans_match_exact_predicate)
{
    const CtRect r{5, 3, 17, 11};
    std::vector<bool> covered(static_cast<std::size_t>(r.width) * r.height,
                              false);
    int spans = 0;
    CtPaintRaster::forEachEllipseSpan(r, [&](int y, int x0, int x1) {
        ++spans;
        for (int x = x0; x < x1; ++x) {
            EXPECT_TRUE(insideExactEllipse(x, y, r));
            covered[static_cast<std::size_t>(y - r.y) * r.width +
                    static_cast<std::size_t>(x - r.x)] = true;
        }
    });
    EXPECT_EQ(spans, r.height);
    for (int y = r.y; y < r.bottom(); ++y)
        for (int x = r.x; x < r.right(); ++x)
            EXPECT_EQ(covered[static_cast<std::size_t>(y - r.y) * r.width +
                              static_cast<std::size_t>(x - r.x)],
                      insideExactEllipse(x, y, r));

    int top = 0, bottom = 0;
    CtPaintRaster::forEachEllipseSpan(r, [&](int y, int x0, int x1) {
        if (y == r.y)
            top = x1 - x0;
        if (y == r.bottom() - 1)
            bottom = x1 - x0;
    });
    EXPECT_EQ(top, bottom);
    EXPECT_TRUE(top > 0);

    int degenerate = 0;
    CtPaintRaster::forEachEllipseSpan(CtRect{0, 0, 1, 9},
                                      [&](int, int, int) { ++degenerate; });
    EXPECT_EQ(degenerate, 0);
}

TEST_CASE(raster_line_square_cap_endpoints)
{
    int thin = 0;
    CtPaintRaster::forEachLinePixel(CtPoint{2, 2}, CtPoint{6, 2}, 1,
                                    [&](int, int) { ++thin; });
    EXPECT_EQ(thin, 5); // inclusive Bresenham horizontal span

    int thick = 0;
    int minX = 1000, maxX = -1000, minY = 1000, maxY = -1000;
    CtPaintRaster::forEachLinePixel(CtPoint{2, 2}, CtPoint{6, 2}, 3,
                                    [&](int x, int y) {
        ++thick;
        if (x < minX) minX = x;
        if (x > maxX) maxX = x;
        if (y < minY) minY = y;
        if (y > maxY) maxY = y;
    });
    EXPECT_EQ(thick, 45); // 5 centers x 3x3 square caps
    EXPECT_EQ(minX, 1);   // first center 2 - half(1)
    EXPECT_EQ(maxX, 7);   // last center 6 + (t(3) - half(1) - 1)
    EXPECT_EQ(minY, 1);
    EXPECT_EQ(maxY, 3);
}

TEST_CASE(painter_geometry_records_clip_and_damage)
{
    CtRecordingBackend backend(CtSize{40, 30});
    auto painter = std::make_unique<CtPainter>();
    EXPECT_TRUE(painter->begin(backend));
    painter->clip(CtRect{5, 5, 20, 20});
    painter->drawLine(CtPoint{0, 15}, CtPoint{39, 15},
                      CtColor{255, 0, 0, 255}, 3);
    painter->fillEllipse(CtRect{0, 0, 30, 30}, CtColor{0, 0, 255, 255});
    painter->end();

    const std::vector<CtPaintCmd>& cmds = backend.commands();
    EXPECT_EQ(cmds.size(), 2u);
    const CtRect wantLineClip{5, 14, 20, 3};
    EXPECT_EQ(cmds[0].type, crisp::ui::CtPaintCmdType::kDrawLine);
    EXPECT_EQ(cmds[0].clip.x, wantLineClip.x);
    EXPECT_EQ(cmds[0].clip.y, wantLineClip.y);
    EXPECT_EQ(cmds[0].clip.width, wantLineClip.width);
    EXPECT_EQ(cmds[0].clip.height, wantLineClip.height);
    EXPECT_EQ(cmds[1].type, crisp::ui::CtPaintCmdType::kFillEllipse);
    EXPECT_EQ(cmds[1].rect.x, 0); // full ellipse geometry preserved
    EXPECT_EQ(cmds[1].rect.width, 30);
    EXPECT_EQ(cmds[1].clip.x, 5);
    EXPECT_EQ(cmds[1].clip.width, 20);

    const CtRegion damage = backend.damage();
    EXPECT_EQ(damage.bounds.x, 5);
    EXPECT_EQ(damage.bounds.y, 5);
    EXPECT_EQ(damage.bounds.width, 20);
    EXPECT_EQ(damage.bounds.height, 20);
}

TEST_CASE(painter_empty_clip_disables_geometry)
{
    CtRecordingBackend backend(CtSize{40, 30});
    auto painter = std::make_unique<CtPainter>();
    EXPECT_TRUE(painter->begin(backend));
    painter->clip(CtRect{}); // clip(empty) => nothing draws
    painter->drawLine(CtPoint{0, 5}, CtPoint{39, 5}, CtColor::black());
    painter->fillEllipse(CtRect{0, 0, 20, 20}, CtColor::black());
    painter->end();
    EXPECT_EQ(painter->commandCount(), 0u);
    EXPECT_EQ(backend.commands().size(), 0u);
}

TEST_CASE(pixel_backend_line_and_ellipse_respect_clip)
{
    CtPaintBackendPixelBuffer backend(CtSize{40, 30});
    auto painter = std::make_unique<CtPainter>();
    EXPECT_TRUE(painter->begin(backend));
    painter->clip(CtRect{5, 5, 20, 20});
    painter->fillEllipse(CtRect{0, 0, 30, 30}, CtColor{0, 0, 255, 255});
    painter->drawLine(CtPoint{0, 15}, CtPoint{39, 15},
                      CtColor{255, 0, 0, 255}, 1);
    painter->end();

    EXPECT_EQ(backend.pixel(10, 15).r, 255); // line inside clip wins
    EXPECT_EQ(backend.pixel(10, 10).b, 255); // ellipse inside clip
    EXPECT_EQ(backend.pixel(2, 15).a, 0);    // outside clip: untouched
    EXPECT_EQ(backend.pixel(30, 15).a, 0);
}

TEST_CASE(painter_budget_rejects_oversized_geometry)
{
    CtRecordingBackend backend(CtSize{500, 200});
    auto painter = std::make_unique<CtPainter>();
    EXPECT_TRUE(painter->begin(backend));
    // (|dx|+1) * t*t = 301 * 10000 > 16384: rejected at record time.
    painter->drawLine(CtPoint{100, 100}, CtPoint{400, 100},
                      CtColor::black(), 100);
    EXPECT_EQ(painter->commandCount(), 0u);
    EXPECT_TRUE(painter->overflowed());
    painter->end();
    EXPECT_EQ(backend.commands().size(), 0u);
}

TEST_CASE(painter_geometry_hot_path_allocates_zero)
{
    CtPaintBackendPixelBuffer backend(CtSize{64, 48});
    auto painter = std::make_unique<CtPainter>();
    const CtColor red{255, 0, 0, 255};
    // Warm-up before arming (construction allocations are cold path).
    EXPECT_TRUE(painter->begin(backend));
    painter->drawLine(CtPoint{1, 1}, CtPoint{10, 10}, red, 1);
    painter->fillEllipse(CtRect{2, 2, 8, 6}, red);
    painter->end();

    g_allocCount.store(0, std::memory_order_relaxed);
    g_counting.store(true, std::memory_order_relaxed);
    EXPECT_TRUE(painter->begin(backend));
    for (int i = 0; i < 20; ++i) {
        painter->drawLine(CtPoint{1, i}, CtPoint{10, i}, red, 1);
        painter->fillEllipse(CtRect{2, i, 8, 6}, red);
    }
    EXPECT_EQ(painter->commandCount(), 40u);
    painter->end();
    g_counting.store(false, std::memory_order_relaxed);
    EXPECT_EQ(g_allocCount.load(std::memory_order_relaxed), 0u);
}

TEST_CASE(raster_isqrt_rounds_down_exactly)
{
    EXPECT_EQ(CtPaintRaster::isqrt(0), 0);
    EXPECT_EQ(CtPaintRaster::isqrt(1), 1);
    EXPECT_EQ(CtPaintRaster::isqrt(3), 1);
    EXPECT_EQ(CtPaintRaster::isqrt(4), 2);
    EXPECT_EQ(CtPaintRaster::isqrt(8), 2);
    EXPECT_EQ(CtPaintRaster::isqrt(9), 3);
    constexpr std::int64_t kMaxRoot = 3037000499LL;
    EXPECT_EQ(CtPaintRaster::isqrt(kMaxRoot * kMaxRoot), kMaxRoot);
    EXPECT_EQ(CtPaintRaster::isqrt(INT64_MAX), kMaxRoot);
}

TEST_CASE(raster_clip_helpers_distinguish_missing_and_empty_clip)
{
    const CtRect surface{0, 0, 20, 10};
    EXPECT_EQ(CtPaintRaster::effectiveClip(CtRect{}, surface, false).width, 20);
    EXPECT_TRUE(CtPaintRaster::effectiveClip(CtRect{}, surface, true).isEmpty());
    const CtRect partial =
        CtPaintRaster::effectiveClip(CtRect{5, 5, 100, 100}, surface, true);
    EXPECT_EQ(partial.width, 15);
    EXPECT_EQ(partial.height, 5);

    std::int64_t lo = 0;
    std::int64_t hi = 20;
    EXPECT_TRUE(CtPaintRaster::clipSpan(5, lo, hi, surface, CtRect{}, false));
    EXPECT_EQ(lo, 0);
    EXPECT_EQ(hi, 20);
    lo = 0;
    hi = 20;
    EXPECT_FALSE(CtPaintRaster::clipSpan(5, lo, hi, surface, CtRect{}, true));

    int x = 3;
    int y = 3;
    EXPECT_TRUE(CtPaintRaster::clipPixel(x, y, surface, CtRect{}, false));
    EXPECT_FALSE(CtPaintRaster::clipPixel(x, y, surface, CtRect{}, true));
    EXPECT_TRUE(CtPaintRaster::clipRect(CtRect{INT_MAX - 2, 0, 100, 5},
                                        surface, false, CtRect{}).isEmpty());
}

TEST_CASE(raster_extreme_coordinates_do_not_overflow)
{
    int emitted = 0;
    CtPaintRaster::forEachEllipseSpan(
        CtRect{INT_MAX - 80, 0, 100, 10},
        [&](int, int, int) { ++emitted; });
    EXPECT_EQ(emitted, 10);

    CtPaintCmd cmd{};
    cmd.type = CtPaintCmdType::kDrawLine;
    cmd.origin = CtPoint{INT_MIN, INT_MIN};
    cmd.end = CtPoint{INT_MAX, INT_MAX};
    cmd.thickness = INT_MAX;
    EXPECT_TRUE(CtPaintRaster::estimateQuadCount(cmd) >
                CtPaintRaster::kMaxQuadsPerCommand);

    CtRecordingBackend backend(CtSize{40, 30});
    auto painter = std::make_unique<CtPainter>();
    EXPECT_TRUE(painter->begin(backend));
    // Exercises lineBounds() clamping across the full int coordinate span;
    // the common budget rejects the huge stroke deterministically.
    painter->drawLine(CtPoint{INT_MIN, 2}, CtPoint{INT_MAX, 2},
                      CtColor::black(), 1);
    EXPECT_EQ(painter->commandCount(), 0u);
    EXPECT_TRUE(painter->overflowed());
    painter->end();
    EXPECT_EQ(backend.commands().size(), 0u);
}

TEST_CASE(painter_accumulated_translate_saturates)
{
    CtRecordingBackend backend(CtSize{40, 20});
    auto painter = std::make_unique<CtPainter>();
    EXPECT_TRUE(painter->begin(backend));
    painter->translate(INT_MAX, 0);
    painter->translate(1, 0); // saturates to INT_MAX, no int overflow
    painter->fillRect(CtRect{0, 0, 4, 4}, CtColor::black());
    EXPECT_EQ(painter->commandCount(), 0u); // off-surface to the right
    painter->translate(INT_MIN, 0);         // INT_MAX + INT_MIN == -1
    painter->translate(-1, 0);              // -2, still no overflow
    painter->fillRect(CtRect{0, 0, 4, 4}, CtColor::black());
    EXPECT_EQ(painter->commandCount(), 1u); // clipped to surface at x in [0,2)
    EXPECT_FALSE(painter->overflowed());
    painter->end();
    EXPECT_EQ(backend.commands()[0].clip.x, 0);
    EXPECT_EQ(backend.commands()[0].clip.width, 2);

    // Full-surface line still paints every pixel at its row.
    CtPaintBackendPixelBuffer pixel(CtSize{40, 20});
    EXPECT_TRUE(painter->begin(pixel));
    painter->drawLine(CtPoint{0, 4}, CtPoint{39, 4},
                      CtColor{255, 0, 0, 255}, 1);
    EXPECT_EQ(painter->commandCount(), 1u);
    painter->end();
    for (int x = 0; x < 40; ++x)
        EXPECT_EQ(pixel.pixel(x, 4).r, 255);
}

TEST_CASE(pixel_backend_raw_batch_and_empty_clip_semantics)
{
    CtPaintBackendPixelBuffer backend(CtSize{20, 12});
    CtPaintCmd raw{};
    raw.type = CtPaintCmdType::kFillRect;
    raw.rect = CtRect{2, 2, 6, 4};
    raw.color = CtColor{255, 0, 0, 255};
    backend.submitCommands(&raw, 1); // hasClip=false: legacy raw batch
    backend.flush(CtRegion{});
    EXPECT_EQ(backend.pixel(3, 3).r, 255);
    EXPECT_EQ(backend.pixel(10, 3).a, 0);

    // Explicit empty clip: every command type is a no-op.
    const CtPaintCmdType types[] = {CtPaintCmdType::kFillRect,
                                    CtPaintCmdType::kDrawText,
                                    CtPaintCmdType::kDrawLine,
                                    CtPaintCmdType::kFillEllipse};
    for (CtPaintCmdType type : types) {
        CtPaintCmd cmd{};
        cmd.type = type;
        cmd.hasClip = true;
        cmd.rect = CtRect{0, 0, 20, 12};
        cmd.origin = CtPoint{2, 2};
        cmd.end = CtPoint{18, 10};
        cmd.color = CtColor{0, 255, 0, 255};
        cmd.text = u"AB";
        backend.submitCommands(&cmd, 1);
        backend.flush(CtRegion{});
    }
    EXPECT_EQ(backend.pixel(3, 3).r, 255);
    EXPECT_EQ(backend.pixel(10, 8).g, 0);
}

TEST_CASE(pixel_backend_line_and_ellipse_match_exact_golden)
{
    const CtRect ell{2, 2, 7, 5};
    const CtColor red{255, 0, 0, 255};
    const CtColor blue{0, 0, 255, 255};
    CtPaintBackendPixelBuffer backend(CtSize{16, 12});
    auto painter = std::make_unique<CtPainter>();
    EXPECT_TRUE(painter->begin(backend));
    painter->fillEllipse(ell, blue);
    painter->drawLine(CtPoint{2, 4}, CtPoint{8, 4}, red, 1);
    painter->end();

    int wantEllipse = 0;
    int gotEllipse = 0;
    int gotLine = 0;
    for (int y = 0; y < 12; ++y) {
        for (int x = 0; x < 16; ++x) {
            const CtColor c = backend.pixel(x, y);
            const bool want = insideExactEllipse(x, y, ell);
            if (want)
                ++wantEllipse;
            if (c.b == 255 && c.a == 255)
                ++gotEllipse;
            if (c.r == 255 && c.a == 255)
                ++gotLine;
            if (y == 4 && x >= 2 && x <= 8)
                EXPECT_EQ(c.r, 255);
            else if (want)
                EXPECT_EQ(c.b, 255);
            else
                EXPECT_EQ(c.a, 0);
        }
    }
    EXPECT_EQ(gotEllipse + gotLine, wantEllipse);
    EXPECT_EQ(gotEllipse, wantEllipse - 7); // line overwrote 7 ellipse pixels
    EXPECT_EQ(gotLine, 7);
}

TEST_CASE(painter_budget_boundary_and_has_clip_flag)
{
    CtRecordingBackend backend(CtSize{600, 200});
    auto painter = std::make_unique<CtPainter>();
    EXPECT_TRUE(painter->begin(backend));
    // 16384 steps * 1 * 1 == budget: accepted.
    painter->drawLine(CtPoint{0, 10}, CtPoint{16383, 10},
                      CtColor::black(), 1);
    // 16385 steps: rejected.
    painter->drawLine(CtPoint{0, 20}, CtPoint{16384, 20},
                      CtColor::black(), 1);
    EXPECT_TRUE(painter->overflowed());
    painter->fillRect(CtRect{0, 0, 4, 4}, CtColor::black());
    painter->end();
    EXPECT_EQ(backend.commands().size(), 2u);
    for (const CtPaintCmd& cmd : backend.commands())
        EXPECT_TRUE(cmd.hasClip);
}

TEST_CASE(backend_skips_unimplemented_arc_command)
{
    // W1-d closes kDrawArc: until then backends assert in debug and skip in
    // release (no else fallback, no accidental fillRect misdispatch).
    CtPaintBackendPixelBuffer backend(CtSize{20, 12});
    CtPaintCmd cmd{};
    cmd.type = CtPaintCmdType::kDrawArc;
    cmd.hasClip = true;
    cmd.clip = CtRect{0, 0, 20, 12};
    cmd.rect = CtRect{0, 0, 20, 12};
    cmd.color = CtColor{255, 0, 0, 255};
#ifdef NDEBUG
    backend.submitCommands(&cmd, 1);
    backend.flush(CtRegion{});
#endif
    EXPECT_EQ(backend.pixel(10, 6).a, 0);
}

} // namespace
