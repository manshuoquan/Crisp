#pragma once

// ct_paint_raster.h -- UI8 W1-a shared integer raster helpers (crisp::ui).
//
// Pure C++17, zero heap allocation, value semantics. Shared by the
// PixelBuffer and RHI backends so both produce identical pixels for the
// kDrawLine / kFillEllipse / kDrawArc primitives.
// Authoritative spec: docs/ui/20-ui8-atomic-widgets-architecture.md sec. 2.3.

#include <algorithm>
#include <cassert>
#include <climits>
#include <cstdint>

#include "ct_geometry.h"    // CtRect
#include "ct_paint_cmd.h"   // CtPaintCmd / CtPaintCmdType
#include "ct_paint_types.h" // CtColor / CtPoint

namespace crisp::ui {
namespace detail {

/// Shared integer rasterizer for UI8 paint primitives.
/// Edge arithmetic uses int64_t to avoid signed-int overflow UB.
struct CtPaintRaster {
    /// Per-command quad/pixel budget; CtPainter rejects commands above it
    /// at record time so all backends see the same command set.
    static constexpr std::uint32_t kMaxQuadsPerCommand = 16384;

    /// Largest w*h for which w^2*(h^2-dy^2) fits in int64_t.
    static constexpr std::int64_t kMaxEllipseProduct = 3037000499LL;

    /// Intersect `box` with the surface and, when clipSet is true, with
    /// `clip`. clipSet distinguishes "no clip()" (full surface) from
    /// "clip(empty)" (nothing draws), per UI2 sec. 4.1/sec. 14.
    static CtRect clipRect(const CtRect& box, const CtRect& surface,
                           bool clipSet, const CtRect& clip) noexcept {
        std::int64_t l = box.x;
        std::int64_t t = box.y;
        std::int64_t r = static_cast<std::int64_t>(box.x) + box.width;
        std::int64_t b = static_cast<std::int64_t>(box.y) + box.height;
        intersectEdges(l, t, r, b, surface);
        if (clipSet)
            intersectEdges(l, t, r, b, clip);
        if (l >= r || t >= b)
            return CtRect{};
        const int x = toIntClamped(l);
        const int y = toIntClamped(t);
        const int w = static_cast<int>(
            std::min<std::int64_t>(r - l, static_cast<std::int64_t>(INT_MAX) - l));
        const int h = static_cast<int>(
            std::min<std::int64_t>(b - t, static_cast<std::int64_t>(INT_MAX) - t));
        return CtRect{x, y, w, h};
    }

    /// Effective backend clip: strict cmd.clip intersect surface when
    /// hasClip is true (an empty result draws nothing); full surface for a
    /// legacy raw batch that carries no explicit clip.
    static CtRect effectiveClip(const CtRect& cmdClip,
                                const CtRect& surface,
                                bool hasClip) noexcept {
        return hasClip ? clipRect(cmdClip, surface, false, CtRect{})
                       : surface;
    }

    /// Clip half-open horizontal span [x0, x1) at row `y` against both
    /// `surface` and, when hasClip is true, `cmdClip`. Returns false if
    /// empty; on true the outputs are clamped into the int coordinate range.
    static bool clipSpan(std::int64_t y, std::int64_t& x0, std::int64_t& x1,
                         const CtRect& surface, const CtRect& cmdClip,
                         bool hasClip) noexcept {
        if (y < surface.y ||
            y >= static_cast<std::int64_t>(surface.y) + surface.height)
            return false;
        x0 = std::max(x0, static_cast<std::int64_t>(surface.x));
        x1 = std::min(x1, static_cast<std::int64_t>(surface.x) + surface.width);
        if (hasClip) {
            if (y < cmdClip.y ||
                y >= static_cast<std::int64_t>(cmdClip.y) + cmdClip.height)
                return false;
            x0 = std::max(x0, static_cast<std::int64_t>(cmdClip.x));
            x1 = std::min(x1, static_cast<std::int64_t>(cmdClip.x) +
                                  cmdClip.width);
        }
        if (x0 < INT_MIN)
            x0 = INT_MIN;
        if (x1 > INT_MAX)
            x1 = INT_MAX;
        return x0 < x1;
    }

    /// Clip one pixel against `surface` and, when hasClip is true, `cmdClip`.
    static bool clipPixel(int& x, int& y, const CtRect& surface,
                          const CtRect& cmdClip, bool hasClip) noexcept {
        if (!contains64(surface, x, y))
            return false;
        if (hasClip && !contains64(cmdClip, x, y))
            return false;
        return true;
    }

    /// Integer floor square root of a non-negative 64-bit value.
    static std::int64_t isqrt(std::int64_t n) noexcept {
        if (n <= 0)
            return 0;
        std::int64_t lo = 0;
        std::int64_t hi = 3037000500LL; // > floor(sqrt(INT64_MAX))
        while (lo < hi) {
            const std::int64_t mid = lo + (hi - lo + 1) / 2;
            if (mid <= n / mid)
                lo = mid;
            else
                hi = mid - 1;
        }
        return lo;
    }

    /// Bresenham line with a square cap of `thickness` pixels at each
    /// center point (even widths biased top-left). Endpoints included.
    template <typename Emit>
    static void forEachLinePixel(CtPoint p1, CtPoint p2, int thickness,
                                 Emit&& emit) {
        const std::int64_t t = thickness < 1 ? 1 : thickness;
        const std::int64_t half = t / 2;
        std::int64_t x = p1.x;
        std::int64_t y = p1.y;
        const std::int64_t dx = absDiff64(p2.x, p1.x);
        const std::int64_t dy = -absDiff64(p2.y, p1.y);
        const std::int64_t sx = p1.x < p2.x ? 1 : -1;
        const std::int64_t sy = p1.y < p2.y ? 1 : -1;
        std::int64_t err = dx + dy;
        for (;;) {
            for (std::int64_t oy = -half; oy < -half + t; ++oy) {
                const std::int64_t py = y + oy;
                for (std::int64_t ox = -half; ox < -half + t; ++ox) {
                    const std::int64_t px = x + ox;
                    if (px >= INT_MIN && px <= INT_MAX && py >= INT_MIN &&
                        py <= INT_MAX)
                        emit(static_cast<int>(px), static_cast<int>(py));
                }
            }
            if (x == p2.x && y == p2.y)
                break;
            const std::int64_t e2 = err * 2;
            if (e2 >= dy) {
                err += dy;
                x += sx;
            }
            if (e2 <= dx) {
                err += dx;
                y += sy;
            }
        }
    }

    /// Exact integer scanline spans of an ellipse inscribed in `rect`.
    /// Pixel centers are (x+0.5, y+0.5); a pixel is inside iff
    /// dx*dx*h*h + dy*dy*w*w <= w*w*h*h with doubled-center coordinates.
    template <typename Emit>
    static void forEachEllipseSpan(const CtRect& rect, Emit&& emit) {
        const std::int64_t w = rect.width;
        const std::int64_t h = rect.height;
        if (w < 2 || h < 2 || w * h > kMaxEllipseProduct)
            return; // degenerate or overflow-prone: no pixels
        const std::int64_t baseY = 2 * static_cast<std::int64_t>(rect.y) + h;
        const std::int64_t yEnd = static_cast<std::int64_t>(rect.y) + h;
        for (std::int64_t y = rect.y; y < yEnd; ++y) {
            const std::int64_t dy = 2 * y + 1 - baseY;
            const std::int64_t rem = h * h - dy * dy;
            if (rem < 0)
                continue;
            const std::int64_t half = isqrt(w * w * rem) / h;
            const std::int64_t x0 =
                static_cast<std::int64_t>(rect.x) + (w - half) / 2;
            const std::int64_t x1 =
                static_cast<std::int64_t>(rect.x) + (w + half + 1) / 2;
            if (y < INT_MIN || y > INT_MAX || x0 > INT_MAX || x1 <= INT_MIN)
                continue;
            emit(static_cast<int>(y), toIntClamped(x0), toIntClamped(x1));
        }
    }

    /// Conservative upper bound on quad/pixel count for one command.
    /// Used by CtPainter at record time to keep all backends consistent.
    static std::uint64_t estimateQuadCount(const CtPaintCmd& cmd) noexcept {
        const std::uint64_t rejected =
            static_cast<std::uint64_t>(kMaxQuadsPerCommand) + 1u;
        switch (cmd.type) {
        case CtPaintCmdType::kFillRect:
            return 1;
        case CtPaintCmdType::kDrawText:
            return 0; // glyph path, not budgeted here
        case CtPaintCmdType::kDrawLine:
            return strokeEstimate(
                absDiff64(cmd.end.x, cmd.origin.x) +
                    absDiff64(cmd.end.y, cmd.origin.y) + 1,
                cmd.thickness, rejected);
        case CtPaintCmdType::kFillEllipse: {
            const std::int64_t rows =
                cmd.hasClip
                    ? std::min<std::int64_t>(cmd.rect.height, cmd.clip.height)
                    : cmd.rect.height;
            return rows > 0 ? static_cast<std::uint64_t>(rows) : 0;
        }
        case CtPaintCmdType::kDrawArc:
            return strokeEstimate(absDiff64(cmd.angleSpan, 0) + 1,
                                  cmd.thickness, rejected);
        default:
            assert(false && "CtPaintRaster: unknown paint command type");
            return rejected;
        }
    }

private:
    /// Clamp a 64-bit edge into the int coordinate range.
    static int toIntClamped(std::int64_t v) noexcept {
        if (v > INT_MAX)
            return INT_MAX;
        if (v < INT_MIN)
            return INT_MIN;
        return static_cast<int>(v);
    }

    /// Non-overflowing absolute difference for int coordinates.
    static std::int64_t absDiff64(int a, int b) noexcept {
        const std::int64_t d =
            static_cast<std::int64_t>(a) - static_cast<std::int64_t>(b);
        return d < 0 ? -d : d;
    }

    /// Intersect 64-bit half-open edges with an int CtRect safely.
    static void intersectEdges(std::int64_t& l, std::int64_t& t,
                               std::int64_t& r, std::int64_t& b,
                               const CtRect& rect) noexcept {
        l = std::max(l, static_cast<std::int64_t>(rect.x));
        t = std::max(t, static_cast<std::int64_t>(rect.y));
        r = std::min(r, static_cast<std::int64_t>(rect.x) + rect.width);
        b = std::min(b, static_cast<std::int64_t>(rect.y) + rect.height);
    }

    /// Half-open point-in-rect test without int edge overflow.
    static bool contains64(const CtRect& rect, int x, int y) noexcept {
        return x >= rect.x &&
               static_cast<std::int64_t>(x) <
                   static_cast<std::int64_t>(rect.x) + rect.width &&
               y >= rect.y &&
               static_cast<std::int64_t>(y) <
                   static_cast<std::int64_t>(rect.y) + rect.height;
    }

    /// Saturating estimate of steps * t * t, failing closed above budget.
    static std::uint64_t strokeEstimate(std::int64_t steps, int thickness,
                                        std::uint64_t rejected) noexcept {
        const std::int64_t t = thickness < 1 ? 1 : thickness;
        if (steps > static_cast<std::int64_t>(kMaxQuadsPerCommand) ||
            t > static_cast<std::int64_t>(kMaxQuadsPerCommand))
            return rejected;
        return static_cast<std::uint64_t>(steps * t * t);
    }
};

} // namespace detail
} // namespace crisp::ui
