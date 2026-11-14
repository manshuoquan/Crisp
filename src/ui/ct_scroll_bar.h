#pragma once

// ct_scroll_bar.h - UI6 scroll bar (crisp::ui).
// EXPLICIT range/value state + a pure-logic thumb-drag state machine
// (docs/ui/10-ui6-architecture.md section 3.2). The bar is an INDEPENDENT
// control - NO scroll container (U6-D4, 03 section 1: advanced containers are
// out of scope); the app connects the value to its content offset.
//
// Part of the CRISP project. Pure C++17, zero Qt/Win32 dependency.

#include <cstdint>
#include <memory>

#include "ct_widget_base.h"

namespace crisp::ui {
class CtPainter; ///< fwd: paint() takes the owner-provided painter (UI5)

/// (UI6) Scroll bar - explicit range/value state + a pure-logic thumb
/// drag state machine (idle/dragging). Horizontal or vertical (fixed at
/// construction). NO scroll container (U6-D4): the app connects the value
/// to its content offset.
class CtScrollBar : public CtWidgetBase {
public:
    /// The bar orientation (fixed at construction; UI6 has no
    /// direction-change API - the owner rebuilds for the other axis).
    enum class Direction : std::uint8_t {
        kHorizontal, ///< track along the x axis (thumb moves left-right)
        kVertical,   ///< track along the y axis (thumb moves top-bottom)
    };

    /// Sanctioned factory (P5): create a scroll bar attached to `parent`.
    /// `preferredLengthPx` is the track-axis length sizeHint reports
    /// (docs/ui/10-ui6-architecture.md section 3.2).
    static std::shared_ptr<CtScrollBar> create(
        const std::shared_ptr<CtWidgetBase>& parent,
        Direction dir = Direction::kVertical, int preferredLengthPx = 100);

    /// Constructor used by the factory (P5: ctor must not touch the tree).
    explicit CtScrollBar(const std::shared_ptr<CtWidgetBase>& parent,
                         Direction dir, int preferredLengthPx = 100);

    /// The current value (clamped to [min, max]).
    int value() const noexcept { return m_value; }

    /// The range minimum (inclusive).
    int min() const noexcept { return m_min; }
    /// The range maximum (inclusive).
    int max() const noexcept { return m_max; }

    /// Set the value, clamped to [min, max]; emits CtScrollChangedPayload
    /// when the value actually changes. Triggers markDamage.
    void setValue(int value);

    /// Set the range (min/max); the current value is clamped into the new
    /// range (emits the semantic event when it moves).
    void setRange(int min, int max);

    /// The key-step size (Arrow keys move by step; Page keys by step*5).
    int step() const noexcept { return m_step; }

    /// Set the key-step size (clamped to [1, kMaxScrollBarStep]).
    void setStep(int step) noexcept;

    /// The track-axis length this bar prefers (sizeHint).
    int preferredLengthPx() const noexcept { return m_preferredLengthPx; }

    /// Set the track-axis preferred length (clamped to >= 0).
    void setPreferredLengthPx(int px) noexcept;

    /// Semantic event: emitted (typed) when the value changes (drag or
    /// key stepping; docs/ui/10-ui6-architecture.md section 3.2).
    crisp::event::CtHandlerToken onScrollChanged(
        crisp::event::CtHandler<crisp::input::CtScrollChangedPayload> handler,
        std::string_view name = {}) {
        return bindScrollChangedHandler(std::move(handler), name);
    }

    /// (UI6) Preferred size: the style's frame (padding/border) + the
    /// fixed thickness (kScrollBarThicknessPx) on the cross axis and the
    /// configured preferred length on the track axis.
    CtSize sizeHint(CtPaintBackend& backend) const noexcept override;

    /// Paint the scroll bar into `painter` within `rect` (widget-local):
    /// the track + the thumb (extendedControlStyle colors, U6-D6). The
    /// painter is PROVIDED by the owner (backing store - WARN-2 ruling).
    void paint(CtPainter& painter, const CtRect& rect) const;

    /// (UI6) The thumb geometry within `rect` (widget-local): the thumb
    /// length along the track axis and its offset from the track start.
    /// Pure geometry - exposed for tests and for the drag hit-test.
    CtRect thumbRect(const CtRect& rect) const noexcept;

protected:
    /// (UI6) The bar's mouse-input hook: a press on the thumb starts a
    /// drag (the thumb follows the pointer along the track); a release
    /// ends it. Pure logic (idle/dragging state machine).
    void onMouseInput(const crisp::input::CtMousePayload& payload) override;

    /// (UI6) The bar's key-input hook: Arrow/Page keys step the value
    /// (Arrow = +-step, Page = +-step*5) along the track axis.
    void onKeyInput(const crisp::input::CtKeyPayload& payload) override;

private:
    /// The track-axis length of a size (width for horizontal, height for
    /// vertical).
    int trackAxis(int w, int h) const noexcept {
        return m_dir == Direction::kHorizontal ? w : h;
    }
    /// The cross-axis length of a size (height for horizontal, width for
    /// vertical).
    int crossAxis(int w, int h) const noexcept {
        return m_dir == Direction::kHorizontal ? h : w;
    }

    /// Clamp a raw value into [min, max].
    int clamp(int v) const noexcept { return v < m_min ? m_min : (v > m_max ? m_max : v); }

    /// Emit CtScrollChangedPayload (current value + range) to the bar's
    /// handlers.
    void emitScrollChanged();

    /// True if the thumb is draggable (the range is non-empty).
    bool draggable() const noexcept { return m_max > m_min; }

    Direction m_dir{Direction::kVertical}; ///< track axis (fixed at ctor)
    int m_min = 0;       ///< range minimum
    int m_max = 0;       ///< range maximum
    int m_value = 0;     ///< current value (clamped)
    int m_step = 1;      ///< key-step size (>= 1)
    int m_preferredLengthPx = 100; ///< track-axis sizeHint length
    bool m_dragging = false; ///< explicit drag state (pure logic)
    int m_dragGrabOffset = 0; ///< pointer offset from the thumb start
                              ///< (track-axis px, captured at press)
};

/// (UI6) Fixed scroll-bar thickness (px) - shared with the style's
/// extendedControlStyle default (U6-D6; must not drift from
/// CtExtendedControlStyle::scrollBarThicknessPx).
inline constexpr int kScrollBarThicknessPx = 16;
/// (UI6) Page-key multiplier (PageUp/PageDown move by step * this).
inline constexpr int kScrollBarPageMultiplier = 5;
/// (UI6) Upper bound for the key-step size: keeps the Page arithmetic
/// (step * kScrollBarPageMultiplier) far away from the int overflow edge.
inline constexpr int kMaxScrollBarStep = 1000000;

} // namespace crisp::ui
