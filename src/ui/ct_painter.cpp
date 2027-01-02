// ct_painter.cpp -- UI2 painter state machine implementation (crisp::ui).
// Record-style command buffer (D1): fillRect/drawText append CtPaintCmd
// values (u16string_view refs -- zero heap allocation, MUST-1); the
// transform+clip are applied AT RECORD TIME (D3); end() hands the batch
// to the backend's flush(damage) in one pass.
// Authoritative spec: docs/ui/05-ui2-architecture.md sec. 4.1 / sec. 10.

#include "ct_painter.h"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <climits> // INT_MAX (PA2: text-length overflow guard)

#include "ct_paint_types.h"   // kFixedCharWidthPx / kFixedLineHeightPx (P1-2)
#include "ct_paint_raster.h"  // CtPaintRaster::clipRect / estimateQuadCount

namespace crisp::ui {

namespace {
/// The fixed glyph cell the UI2 record pipeline assumes (P1-2 fix: the
/// painter's clip/damage math MUST agree with the PixelBuffer backend's
/// drawText -- both use the SHARED constants, so they cannot drift).
constexpr int kTextCellWidthPx = kFixedCharWidthPx;
constexpr int kTextCellHeightPx = kFixedLineHeightPx;

/// Explicit per-command damage (UI8 W1-a: no else fallback).
CtRect commandDamage(const CtPaintCmd& cmd) noexcept {
    switch (cmd.type) {
    case CtPaintCmdType::kFillRect:
        return cmd.rect; // already clipped: fillRect sets cmd.rect = cmd.clip
    case CtPaintCmdType::kFillEllipse:
        return cmd.clip;
    case CtPaintCmdType::kDrawText:
    case CtPaintCmdType::kDrawLine:
    case CtPaintCmdType::kDrawArc:
        return cmd.clip;
    default:
        assert(false && "CtPainter: unknown paint command type");
        return CtRect{};
    }
}

/// Clamp a 64-bit coordinate into the int range without narrowing UB.
int clampInt(std::int64_t v) noexcept {
    if (v > INT_MAX)
        return INT_MAX;
    if (v < INT_MIN)
        return INT_MIN;
    return static_cast<int>(v);
}

/// Saturating addition of an int delta to an int-ranged 64-bit coordinate.
std::int64_t satAddCoord(std::int64_t base, int delta) noexcept {
    return clampInt(base + static_cast<std::int64_t>(delta));
}

/// Bounding rect of a thick line (square caps included), clamped so that
/// int edges and widths never overflow even for extreme coordinates.
CtRect lineBounds(const CtPoint& p1, const CtPoint& p2,
                  int thickness) noexcept {
    const std::int64_t t = thickness < 1 ? 1 : thickness;
    const std::int64_t half = t / 2;
    const std::int64_t l =
        (p1.x < p2.x ? static_cast<std::int64_t>(p1.x) : p2.x) - half;
    const std::int64_t top =
        (p1.y < p2.y ? static_cast<std::int64_t>(p1.y) : p2.y) - half;
    const std::int64_t r =
        (p1.x > p2.x ? static_cast<std::int64_t>(p1.x) : p2.x) + t - half;
    const std::int64_t bottom =
        (p1.y > p2.y ? static_cast<std::int64_t>(p1.y) : p2.y) + t - half;
    std::int64_t cl = std::max<std::int64_t>(l, INT_MIN);
    std::int64_t ct = std::max<std::int64_t>(top, INT_MIN);
    const std::int64_t cr = std::min<std::int64_t>(r, INT_MAX);
    const std::int64_t cb = std::min<std::int64_t>(bottom, INT_MAX);
    if (cl >= cr || ct >= cb)
        return CtRect{};
    // Keep the far (right/bottom) edge when a span exceeds INT_MAX by
    // shifting the near edge inward, so surface clipping sees the true edge.
    std::int64_t w = cr - cl;
    if (w > INT_MAX) {
        cl = cr - INT_MAX;
        w = INT_MAX;
    }
    std::int64_t h = cb - ct;
    if (h > INT_MAX) {
        ct = cb - INT_MAX;
        h = INT_MAX;
    }
    return CtRect{static_cast<int>(cl), static_cast<int>(ct),
                  static_cast<int>(w), static_cast<int>(h)};
}
} // namespace

bool CtPainter::begin(CtPaintBackend& backend) noexcept {
    // Already active: refuse without overwriting the current session
    // (sec. 14 boundary table).
    if (m_backend)
        return false;
    // The backend's size() is the thread-guard anchor (WARN-E): a
    // foreign-thread call asserts in debug and returns an EMPTY size in
    // release -- the session then degrades to no-op (the sec. 8.2
    // begin-rejected-on-foreign-thread test).
    const CtSize surface = backend.size();
    if (surface.isEmpty())
        return false;
    m_backend = &backend;
    m_surfaceSize = surface; // PA5: cached -- clipped() uses this, never
                             // re-queries backend.size() (thread-guard
                             // anchor stays in begin() only)
    m_cmdCount = 0;
    m_overflowed = false;
    m_stackDepth = 0;
    m_state = CtPaintState{};
    return true;
}

void CtPainter::end() noexcept {
    // Idempotent: end() without a session is a documented no-op (sec. 14).
    if (!m_backend)
        return;
    CtPaintBackend* backend = m_backend;
    m_backend = nullptr;
    // The session's dirty region: the union of every recorded command's
    // bounds (device coordinates, D3). UI2 uses ONE bounding rect (D2).
    // The kDrawText damage uses the SAME w=size*8, h=16 metrics as the
    // record-time clip check (PA4 audit MUST: a 1x1 text damage would
    // underestimate the dirty region for any damage-respecting backend).
    CtRegion damage;
    for (std::size_t i = 0; i < m_cmdCount; ++i)
        damage.add(commandDamage(m_cmds[i]));
    // Hand the recorded batch to the backend through the INTERFACE
    // (PA4: submitCommands -- no dynamic_cast, no friend channel; any
    // backend receives the batch uniformly). The buffer stays valid
    // until end() returns (synchronous execute).
    backend->submitCommands(m_cmds, m_cmdCount);
    // One flush pass = the frame sequence (MUST-3: painter.end() ->
    // backend.flush(damage)).
    backend->flush(damage);
    // WARN-5 ruling: end() clears the buffer and RESETS the overflow
    // flag; the session is over.
    m_cmdCount = 0;
    m_overflowed = false;
    m_stackDepth = 0;
}

bool CtPainter::isActive() const noexcept {
    return m_backend != nullptr;
}

void CtPainter::save() {
    // Full stack (kMaxStackDepth): debug assert / release no-op + set
    // overflowed (WARN-1 ruling, same discipline as D9).
    if (!m_backend)
        return; // not in a session: no-op (sec. 14)
    if (m_stackDepth >= kMaxStackDepth) {
        assert(false && "CtPainter::save: save stack overflow");
        m_overflowed = true;
        return;
    }
    m_stack[m_stackDepth] = m_state;
    ++m_stackDepth;
    tracePaintState(); // WARN-A: stack-depth changes are observable
}

void CtPainter::restore() {
    if (!m_backend)
        return; // not in a session: no-op (sec. 14)
    if (m_stackDepth == 0)
        return; // empty stack: documented no-op (sec. 14)
    --m_stackDepth;
    m_state = m_stack[m_stackDepth];
    tracePaintState();
}

std::size_t CtPainter::stackDepth() const noexcept {
    return m_stackDepth;
}

void CtPainter::translate(int dx, int dy) noexcept {
    if (!m_backend)
        return; // no-op outside a session (sec. 14)
    // 64-bit saturating accumulation: repeated translate() calls can never
    // overflow even at INT_MIN/INT_MAX (UI8 W1-a overflow hardening).
    m_state.tx = satAddCoord(m_state.tx, dx);
    m_state.ty = satAddCoord(m_state.ty, dy);
}

void CtPainter::clip(const CtRect& rect) noexcept {
    if (!m_backend)
        return; // no-op outside a session (sec. 14)
    // Clip is intersected with the current clip (D3 / sec. 4.1 contract).
    // FIRST clip() call (clipSet false): adopt `rect` directly -- the
    // default CtRect{} (all-zero) is NOT a valid "full surface" clip, so
    // intersecting with it would wrongly empty the clip. Subsequent
    // calls intersect (clipSet true). An EMPTY rect still sets clipSet
    // (clip(empty) = nothing draws, sec. 4.1/sec. 14).
    if (!m_state.clipSet)
        m_state.clip = rect;
    else
        m_state.clip = m_state.clip.intersect(rect);
    m_state.clipSet = true;
}

void CtPainter::fillRect(const CtRect& rect, const CtColor& color) noexcept {
    if (!m_backend)
        return; // no-op outside a session (sec. 14)
    const CtRect devRect = clipped(translated(rect));
    if (devRect.isEmpty())
        return; // empty after translate+clip: nothing to draw
    CtPaintCmd cmd{};
    cmd.type = CtPaintCmdType::kFillRect;
    cmd.rect = devRect;
    cmd.color = color;
    cmd.hasClip = true;
    cmd.clip = devRect;
    appendCmd(cmd);
}

void CtPainter::drawText(const CtPoint& origin, const std::u16string_view& text,
                         const CtFont& font, const CtColor& color) noexcept {
    if (!m_backend)
        return; // no-op outside a session (sec. 14)
    const CtPoint devOrigin = translated(origin);
    // Clip against the current clip using the fixed UI2 text metrics
    // (charWidth = kTextCellWidthPx, lineHeight = kTextCellHeightPx -- the
    // SHARED constants, P1-2): the command is only recorded when any part
    // of its cell falls inside the clip.
    // PA2 (audit MUST): reject absurd text lengths BEFORE the int
    // multiply -- text.size() * kTextCellWidthPx must fit int (device
    // coords are int). A text wider than INT_MAX/kTextCellWidthPx pixels
    // can never draw anyway.
    if (text.size() >
        static_cast<std::size_t>(INT_MAX / kTextCellWidthPx))
        return; // silently reject: unbounded text is a caller bug
    const int w = static_cast<int>(text.size()) * kTextCellWidthPx;
    const CtRect textRect{devOrigin.x, devOrigin.y, w, kTextCellHeightPx};
    if (clipped(textRect).isEmpty())
        return;
    CtPaintCmd cmd{};
    cmd.type = CtPaintCmdType::kDrawText;
    cmd.origin = devOrigin;
    cmd.color = color;
    cmd.hasClip = true;
    cmd.clip = clipped(textRect);
    // MUST-1: the command stores the pixel size as a value and BOTH the
    // family and the text as u16string_view REFS into caller-owned
    // storage -- no copy, zero heap allocation (record path).
    cmd.fontPixelSize = font.pixelSize;
    cmd.family = font.family;
    cmd.text = text;
    appendCmd(cmd);
}

void CtPainter::drawLine(const CtPoint& p1, const CtPoint& p2,
                         const CtColor& color, int thickness) noexcept {
    if (!m_backend)
        return;
    const int t = thickness < 1 ? 1 : thickness;
    const CtPoint a = translated(p1);
    const CtPoint b = translated(p2);
    const CtRect clip = clipped(lineBounds(a, b, t));
    if (clip.isEmpty())
        return;
    CtPaintCmd cmd{};
    cmd.type = CtPaintCmdType::kDrawLine;
    cmd.origin = a;
    cmd.end = b;
    cmd.thickness = t;
    cmd.color = color;
    cmd.hasClip = true;
    cmd.clip = clip;
    if (detail::CtPaintRaster::estimateQuadCount(cmd) >
        detail::CtPaintRaster::kMaxQuadsPerCommand) {
        m_overflowed = true;
        return;
    }
    appendCmd(cmd);
}

void CtPainter::fillEllipse(const CtRect& rect, const CtColor& color) noexcept {
    if (!m_backend)
        return;
    const CtRect devRect = translated(rect);
    const CtRect clip = clipped(devRect);
    if (clip.isEmpty())
        return;
    CtPaintCmd cmd{};
    cmd.type = CtPaintCmdType::kFillEllipse;
    cmd.rect = devRect; // full geometry: clipping must not reshape the ellipse
    cmd.color = color;
    cmd.hasClip = true;
    cmd.clip = clip;
    if (detail::CtPaintRaster::estimateQuadCount(cmd) >
        detail::CtPaintRaster::kMaxQuadsPerCommand) {
        m_overflowed = true;
        return;
    }
    appendCmd(cmd);
}

std::size_t CtPainter::commandCount() const noexcept {
    return m_cmdCount;
}

bool CtPainter::overflowed() const noexcept {
    return m_overflowed;
}

bool CtPainter::appendCmd(const CtPaintCmd& cmd) noexcept {
    // Overflow: reject the command and set the flag (D9). The already
    // recorded commands remain valid -- end() still flushes them.
    if (m_cmdCount >= kMaxPaintCmds) {
        m_overflowed = true;
        return false;
    }
    m_cmds[m_cmdCount] = cmd;
    ++m_cmdCount;
    return true;
}

CtRect CtPainter::translated(const CtRect& rect) const noexcept {
    return CtRect{clampInt(static_cast<std::int64_t>(rect.x) + m_state.tx),
                  clampInt(static_cast<std::int64_t>(rect.y) + m_state.ty),
                  rect.width, rect.height};
}

CtPoint CtPainter::translated(const CtPoint& p) const noexcept {
    return CtPoint{clampInt(static_cast<std::int64_t>(p.x) + m_state.tx),
                   clampInt(static_cast<std::int64_t>(p.y) + m_state.ty)};
}

CtRect CtPainter::clipped(const CtRect& rect) const noexcept {
    // PA5: uses the size CACHED at begin() -- never re-queries
    // backend->size() here (a foreign-thread call would abort in debug;
    // the thread guard belongs to begin() alone, sec. 5.1/sec. 14).
    return detail::CtPaintRaster::clipRect(
        rect, CtRect{0, 0, m_surfaceSize.width, m_surfaceSize.height},
        m_state.clipSet, m_state.clip);
}

void CtPainter::tracePaintState() noexcept {
    // WARN-A ruling: when a trace sink is injected, save/restore stack-
    // depth changes are recorded as kPaintState records -- an INDEPENDENT
    // phase (never reuses kDamage, so the kDamage->kPainted pairing is
    // never polluted, sec. 7.2 / sec. 8.2 pairing-purity test). No sink -> only
    // stackDepth() is observable.
    if (!m_sink)
        return;
    CtWidgetRecord rec;
    rec.phase = CtWidgetPhase::kPaintState;
    rec.objectId = 0;   ///< painter is not a widget: neutral identity
    rec.parentObjectId = 0;
    rec.when = std::chrono::steady_clock::now();
    rec.damageRectCount = static_cast<std::uint32_t>(m_stackDepth);
    m_sink->record(rec);
}

} // namespace crisp::ui
