// ct_slider.cpp - UI8 W1-b CtSlider implementation (crisp::ui).
// Authoritative spec: docs/ui/20-ui8-atomic-widgets-architecture.md
// rev.3 sec. 4 / sec. 4.1 (track click bypasses step quantization).

#include "ct_slider.h"

#include <algorithm>

#include "ct_paint_backend.h"
#include "ct_painter.h"
#include "ct_style.h"
#include "ct_style_basic.h"   // defaultStyle() (UI5)

namespace crisp::ui {

std::shared_ptr<CtSlider> CtSlider::create(
    const std::shared_ptr<CtWidgetBase>& parent, Orientation orientation,
    int min, int max, int value) {
    return CtWidgetBase::createWidget<CtSlider>(parent, orientation, min, max,
                                                value);
}

CtSlider::CtSlider(const std::shared_ptr<CtWidgetBase>& parent,
                   Orientation orientation, int min, int max, int value)
    : CtAbstractSlider(parent, orientation, min, max, value, 1, 10) {}

CtRect CtSlider::trackRect(const CtRect& rect) const noexcept {
    if (orientation() == Orientation::kHorizontal) {
        const int w = rect.width - 2 * kTrackInsetPx;
        return w > 0 ? CtRect{rect.x + kTrackInsetPx, rect.y, w, rect.height}
                     : CtRect{};
    }
    const int h = rect.height - 2 * kTrackInsetPx;
    return h > 0 ? CtRect{rect.x, rect.y + kTrackInsetPx, rect.width, h}
                 : CtRect{};
}

int CtSlider::thumbCenter(const CtRect& rect) const noexcept {
    const CtRect track = trackRect(rect);
    const std::int64_t span = static_cast<std::int64_t>(maximum()) - minimum();
    if (track.isEmpty() || span <= 0)
        return orientation() == Orientation::kHorizontal ? rect.x + kTrackInsetPx
                                                         : rect.y + kTrackInsetPx;
    const std::int64_t len =
        orientation() == Orientation::kHorizontal ? track.width : track.height;
    const std::int64_t rel =
        static_cast<std::int64_t>(value()) - minimum();
    const std::int64_t offset = (rel * len + span / 2) / span;
    const std::int64_t base =
        (orientation() == Orientation::kHorizontal ? rect.x : rect.y) +
        kTrackInsetPx;
    return static_cast<int>(base + std::min<std::int64_t>(offset, len));
}

CtRect CtSlider::thumbRectLocal(const CtRect& rect) const noexcept {
    if (rect.isEmpty())
        return CtRect{};
    const int c = thumbCenter(rect);
    const int t = 2 * kThumbHalfPx;
    return orientation() == Orientation::kHorizontal
               ? CtRect{c - kThumbHalfPx, rect.y, t, rect.height}
               : CtRect{rect.x, c - kThumbHalfPx, rect.width, t};
}

int CtSlider::trackValueAt(int pos, const CtRect& local) const noexcept {
    const CtRect track = trackRect(local);
    const std::int64_t span = static_cast<std::int64_t>(maximum()) - minimum();
    if (track.isEmpty() || span <= 0)
        return value();
    const std::int64_t len =
        orientation() == Orientation::kHorizontal ? track.width : track.height;
    const std::int64_t base =
        (orientation() == Orientation::kHorizontal ? track.x : track.y);
    // Clamp the axis first: the result is clamped to [min,max] anyway, and
    // this bounds num = (pos-base)*span by len*span < 2^63 (no int64 UB)
    // even for INT_MIN/INT_MAX ranges and arbitrary drag coordinates.
    const std::int64_t clamped =
        std::min<std::int64_t>(std::max<std::int64_t>(pos, base), base + len);
    const std::int64_t num = (clamped - base) * span;
    // Round half away from zero on num / len (len > 0).
    const std::int64_t q = (num + len / 2) / len;
    const std::int64_t v = static_cast<std::int64_t>(minimum()) + q;
    const std::int64_t hi = maximum();
    const std::int64_t lo = minimum();
    return static_cast<int>(v < lo ? lo : (v > hi ? hi : v));
}

int CtSlider::axisPos(const crisp::input::CtMousePayload& payload) const noexcept {
    return orientation() == Orientation::kHorizontal ? payload.x : payload.y;
}

void CtSlider::onMouseInput(const crisp::input::CtMousePayload& payload) {
    const CtRect local{0, 0, geometry().width, geometry().height};
    switch (payload.action) {
    case crisp::input::CtMouseAction::kPress: {
        if (!localHitTest(payload.x, payload.y))
            break;
        if (thumbRectLocal(local).contains(payload.x, payload.y)) {
            m_dragging = true;
        } else {
            // Track click: direct value, no singleStep/pageStep quantization.
            setValueInternal(trackValueAt(axisPos(payload), local), false);
        }
        break;
    }
    case crisp::input::CtMouseAction::kMove:
        if (m_dragging)
            setValueInternal(trackValueAt(axisPos(payload), local), true);
        break;
    case crisp::input::CtMouseAction::kRelease:
    case crisp::input::CtMouseAction::kDblClick:
        m_dragging = false;
        break;
    }
}

CtSize CtSlider::sizeHint(CtPaintBackend& backend) const noexcept {
    (void)backend;
    const CtSize frame = effectiveStyle().sizeHint(*this);
    constexpr int kPreferredLengthPx = 80;
    constexpr int kCrossPx = 16;
    return orientation() == Orientation::kHorizontal
               ? CtSize{kPreferredLengthPx + frame.width,
                        kCrossPx + frame.height}
               : CtSize{kCrossPx + frame.width,
                        kPreferredLengthPx + frame.height};
}

void CtSlider::paint(CtPainter& painter, const CtRect& rect) const {
    if (rect.isEmpty())
        return;
    const CtStyle& s = effectiveStyle();
    const CtColor groove = s.backgroundColor(*this);
    const CtColor border = s.borderColor(*this);
    const CtRect track = trackRect(rect);
    const CtRect thumb = thumbRectLocal(rect);
    if (track.isEmpty())
        return;
    painter.fillRect(track, groove);
    // Five bounded tick marks (no labels, deterministic for any range).
    constexpr int kTicks = 5;
    const std::int64_t tickSpan =
        (orientation() == Orientation::kHorizontal ? track.width
                                                   : track.height) - 1;
    for (int i = 0; i < kTicks; ++i) {
        const std::int64_t off = tickSpan * i / (kTicks - 1);
        if (orientation() == Orientation::kHorizontal) {
            const int x = track.x + static_cast<int>(off);
            painter.drawLine(CtPoint{x, rect.bottom() - 3},
                             CtPoint{x, rect.bottom() - 1}, border, 1);
        } else {
            const int y = track.y + static_cast<int>(off);
            painter.drawLine(CtPoint{rect.right() - 3, y},
                             CtPoint{rect.right() - 1, y}, border, 1);
        }
    }
    if (!thumb.isEmpty())
        painter.fillRect(thumb, border);
}

} // namespace crisp::ui
