// ct_scroll_bar.cpp - UI6 scroll bar implementation (crisp::ui).
//
// Pure-logic range/value state + thumb-drag state machine (idle/dragging).
// No platform calls; input arrives via the onMouseInput/onKeyInput hooks
// (CtWidgetBase::dispatchInput after the disabled gate). Painting asks the
// style (UI5 P3). Authoritative spec: docs/ui/10-ui6-architecture.md section 3.2.

#include "ct_scroll_bar.h"

#include <algorithm>
#include <utility>

#include "ct_paint_backend.h" // CtPaintBackend (paint surface)
#include "ct_painter.h"       // CtPainter (begin/fillRect/drawText)
#include "ct_style.h"         // CtStyle / CtExtendedControlStyle (paint)
#include "ct_style_basic.h"   // defaultStyle() (UI5)

namespace crisp::ui {

std::shared_ptr<CtScrollBar> CtScrollBar::create(
    const std::shared_ptr<CtWidgetBase>& parent, Direction dir,
    int preferredLengthPx) {
    // P5 sanctioned factory (see CtPushButton::create).
    return CtWidgetBase::createWidget<CtScrollBar>(parent, dir,
                                                   preferredLengthPx);
}

CtScrollBar::CtScrollBar(const std::shared_ptr<CtWidgetBase>& parent,
                         Direction dir, int preferredLengthPx)
    : CtWidgetBase(parent),
      m_dir(dir),
      m_preferredLengthPx(preferredLengthPx > 0 ? preferredLengthPx : 0) {}

void CtScrollBar::setValue(int value) {
    if (!assertSameThread())
        return;
    const int clamped = clamp(value);
    if (clamped == m_value)
        return;
    m_value = clamped;
    markDamage(geometry());
    emitScrollChanged();
}

void CtScrollBar::setRange(int min, int max) {
    if (!assertSameThread())
        return;
    // Normalize: min > max swaps (a degenerate caller range is corrected
    // instead of silently accepted - the range contract is [min, max]).
    if (min > max)
        std::swap(min, max);
    if (min == m_min && max == m_max)
        return;
    m_min = min;
    m_max = max;
    const int clamped = clamp(m_value);
    if (clamped != m_value) {
        m_value = clamped;
        emitScrollChanged();
    }
    markDamage(geometry());
}

void CtScrollBar::setStep(int step) noexcept {
    if (!assertSameThread())
        return;
    // Clamp into [1, kMaxScrollBarStep]: a huge step would otherwise
    // overflow the Page = step * kScrollBarPageMultiplier arithmetic.
    if (step < 1)
        step = 1;
    else if (step > kMaxScrollBarStep)
        step = kMaxScrollBarStep;
    m_step = step;
}

void CtScrollBar::setPreferredLengthPx(int px) noexcept {
    if (!assertSameThread())
        return;
    m_preferredLengthPx = px > 0 ? px : 0;
}

void CtScrollBar::onMouseInput(const crisp::input::CtMousePayload& payload) {
    // The thumb-drag state machine (pure logic). Coordinates are
    // WIDGET-LOCAL (crisp::input contract), so the thumb geometry is taken
    // from the LOCAL rect {0,0,w,h} - thumbRect() adds rect.x/rect.y, and
    // feeding it geometry() (parent-local) would offset the hit-test on
    // any non-zero parent origin.
    const CtRect local{0, 0, geometry().width, geometry().height};
    switch (payload.action) {
    case crisp::input::CtMouseAction::kPress: {
        if (!localHitTest(payload.x, payload.y))
            break; // press outside: ignore
        if (!draggable())
            break; // empty range: no thumb to grab
        const CtRect thumb = thumbRect(local);
        const int p = trackAxis(payload.x, payload.y);
        const int t = trackAxis(thumb.x, thumb.y);
        if (p >= t && p < t + trackAxis(thumb.width, thumb.height)) {
            // Press ON the thumb: start the drag; remember the grab
            // offset (the pointer's position within the thumb) so the
            // thumb does not jump.
            m_dragging = true;
            m_dragGrabOffset = p - t;
        }
        // Press on the track OUTSIDE the thumb: page-step (not in UI6
        // scope - the drag contract only covers the thumb; a track click
        // is a no-op, U6-D4 keeps the bar minimal).
        break;
    }
    case crisp::input::CtMouseAction::kMove: {
        if (!m_dragging)
            break;
        // The thumb follows the pointer: value = min + (pointer - grab
        // offset) mapped through the track range.
        const CtRect thumb = thumbRect(local);
        const int trackLen = trackAxis(geometry().width, geometry().height);
        const int thumbLen = trackAxis(thumb.width, thumb.height);
        if (trackLen <= thumbLen)
            break; // degenerate track (max == min): nothing to drag
        const int p = trackAxis(payload.x, payload.y);
        const int pos = p - m_dragGrabOffset;
        const int usable = trackLen - thumbLen;
        // Map the position to the value range. Everything is computed in
        // 64 bits and clamped to [min, max] BEFORE the narrowing cast: a
        // wide range (e.g. INT_MIN..INT_MAX) times a large pointer offset
        // would otherwise overflow (signed overflow = UB), and the final
        // value must stay inside the range.
        const std::int64_t range = static_cast<std::int64_t>(m_max) - m_min;
        std::int64_t rel = (range * pos + (usable / 2)) / usable;
        if (rel < 0)
            rel = 0;
        else if (rel > range)
            rel = range;
        const std::int64_t newValue = static_cast<std::int64_t>(m_min) + rel;
        setValue(static_cast<int>(newValue));
        break;
    }
    case crisp::input::CtMouseAction::kRelease:
    case crisp::input::CtMouseAction::kDblClick: {
        m_dragging = false;
        break;
    }
    }
}

void CtScrollBar::onKeyInput(const crisp::input::CtKeyPayload& payload) {
    // Key stepping along the track axis (Arrow = +-step, Page = +-step*5).
    // Only PRESS legs step (releases never move - same rule as the line
    // edit's editing keys). All arithmetic runs in 64 bits so a large step
    // (or Page = step * kScrollBarPageMultiplier) cannot overflow int
    // (signed overflow is UB); setValue() clamps to [min, max].
    if (!isKeyPress(payload))
        return;

    std::int64_t delta = 0;
    switch (payload.key) {
    case crisp::input::CtKeyButton::kArrowUp:
    case crisp::input::CtKeyButton::kArrowLeft:
        delta = -static_cast<std::int64_t>(m_step);
        break;
    case crisp::input::CtKeyButton::kArrowDown:
    case crisp::input::CtKeyButton::kArrowRight:
        delta = static_cast<std::int64_t>(m_step);
        break;
    case crisp::input::CtKeyButton::kPageUp:
        delta = -static_cast<std::int64_t>(m_step) * kScrollBarPageMultiplier;
        break;
    case crisp::input::CtKeyButton::kPageDown:
        delta = static_cast<std::int64_t>(m_step) * kScrollBarPageMultiplier;
        break;
    default:
        return; // non-stepping key: no-op
    }
    // NOTE: both arrow directions map to the value axis regardless of the
    // bar orientation (a vertical bar's ArrowUp = value--, ArrowDown =
    // value++; a horizontal bar's ArrowLeft = value--, ArrowRight = ++).
    // The sum is clamped in 64 bits before setValue() narrows it.
    const std::int64_t next =
        static_cast<std::int64_t>(m_value) + delta;
    const std::int64_t lo = m_min;
    const std::int64_t hi = m_max;
    const std::int64_t clampedNext = next < lo ? lo : (next > hi ? hi : next);
    setValue(static_cast<int>(clampedNext));
}

CtSize CtScrollBar::sizeHint(CtPaintBackend& backend) const noexcept {
    // U6-D6 formula: style frame (padding/border) + fixed thickness on
    // the cross axis; the track-axis length is the configured preferred
    // length. The thickness comes from the style, but a style that leaves
    // the extended field at its zero default must NOT collapse the bar -
    // fall back to the shared kScrollBarThicknessPx constant.
    const CtStyle& s = effectiveStyle();
    const CtSize frame = s.sizeHint(*this);
    const int styled = s.extendedControlStyle(*this).scrollBarThicknessPx;
    const int thickness = styled > 0 ? styled : kScrollBarThicknessPx;
    (void)backend; // no text metrics needed (a scroll bar has no text)
    return (m_dir == Direction::kHorizontal)
               ? CtSize{m_preferredLengthPx + frame.width,
                        thickness + frame.height}
               : CtSize{thickness + frame.width,
                        m_preferredLengthPx + frame.height};
}

CtRect CtScrollBar::thumbRect(const CtRect& rect) const noexcept {
    // Pure geometry: the thumb length along the track axis = the track
    // length when the range is empty (max == min - the thumb fills the
    // track and cannot move); otherwise the thumb is a fixed minimum
    // proportion of the track. The thumb offset maps (value-min)/(max-min)
    // through the usable track.
    if (!draggable())
        return rect; // empty range: the whole track is the thumb

    const int trackLen = trackAxis(rect.width, rect.height);
    const int cross = crossAxis(rect.width, rect.height);
    if (trackLen <= 0)
        return CtRect{rect.x, rect.y, 0, 0}; // degenerate track
    // Minimum thumb length (px) - the bar stays grabbable even for huge
    // ranges.
    constexpr int kMinThumbLenPx = 16;
    const std::int64_t range = static_cast<std::int64_t>(m_max) - m_min;
    // Thumb length: 16px per unit of range, floored at kMinThumbLenPx.
    // Computed in 64 bits (trackLen * 16 can overflow int on a very wide
    // widget) and clamped to the track length below.
    const std::int64_t fraction =
        (static_cast<std::int64_t>(trackLen) * 16) / range;
    const std::int64_t wantLen = std::max<std::int64_t>(
        fraction < kMinThumbLenPx ? kMinThumbLenPx : fraction, 1);
    const int thumbLen =
        static_cast<int>(wantLen > trackLen ? trackLen : wantLen);
    // Clamp the thumb INTO the track: a narrow track (trackLen < 16px)
    // must not produce a thumb longer than the track (WARN-4: the usable
    // span and the offset stay in-bounds; the painter clip would otherwise
    // be the only guard).
    const int usable = trackLen - thumbLen;
    // Offset: (value - min) / range * usable, in 64 bits then narrowed
    // (the product can exceed int for a wide range).
    const std::int64_t rel = static_cast<std::int64_t>(m_value) - m_min;
    const int pos = static_cast<int>((rel * usable) / range);

    if (m_dir == Direction::kHorizontal)
        return CtRect{rect.x + pos, rect.y, thumbLen, cross};
    return CtRect{rect.x, rect.y + pos, cross, thumbLen};
}

void CtScrollBar::emitScrollChanged() {
    crisp::input::CtScrollChangedPayload payload;
    payload.value = m_value;
    payload.min = m_min;
    payload.max = m_max;
    emitSemantic(payload);
}

void CtScrollBar::paint(CtPainter& painter, const CtRect& rect) const {
    // The bar paints the track + the thumb by ASKING the style (P3):
    // track/thumb colors come from extendedControlStyle (U6-D6). The
    // painter is owned by the backing store (WARN-2 ruling); already
    // active with the widget-local transform.
    const CtStyle& s = effectiveStyle();
    const CtExtendedControlStyle ext = s.extendedControlStyle(*this);

    // Track (the full widget surface).
    painter.fillRect(rect, ext.scrollTrack);

    // Thumb (only when the range is non-empty).
    if (draggable()) {
        const CtRect thumb = thumbRect(rect);
        painter.fillRect(thumb, ext.scrollThumb);
    }
}

} // namespace crisp::ui
