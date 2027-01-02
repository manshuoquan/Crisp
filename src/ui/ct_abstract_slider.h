#pragma once

// ct_abstract_slider.h - UI8 W1-b Qt QAbstractSlider counterpart
// (crisp::ui). Abstract base holding range/value/step/orientation state
// with deterministic clamping and semantic emission. no create() factory.
//
// Authoritative spec: docs/ui/20-ui8-atomic-widgets-architecture.md sec. 4.

#include <cstdint>
#include <memory>

#include "ct_widget_base.h"

namespace crisp::ui {
class CtPainter; ///< fwd: paint() takes the owner-provided painter (UI5)

/// (UI8 W1-b) Abstract slider state base. No factory: concrete subclasses
/// (CtSlider / W1-d CtDial) derive and supply thumb geometry.
class CtAbstractSlider : public CtWidgetBase {
public:
    /// Slider orientation (fixed at construction).
    enum class Orientation : std::uint8_t { kHorizontal, kVertical };

    /// Range minimum (read on the widget affinity thread).
    int minimum() const noexcept { return m_min; }
    /// Range maximum (read on the widget affinity thread).
    int maximum() const noexcept { return m_max; }
    /// Current clamped value (read on the widget affinity thread).
    int value() const noexcept { return m_value; }
    /// Arrow-key step size (>= 1).
    int singleStep() const noexcept { return m_singleStep; }
    /// Page-key step size (>= 1).
    int pageStep() const noexcept { return m_pageStep; }
    /// Fixed track orientation (read on the widget affinity thread).
    Orientation orientation() const noexcept { return m_orientation; }

    /// Set the range; normalizes min > max by swapping and clamps the value.
    void setRange(int min, int max);
    /// Set the value (clamped); emits CtValueChangedPayload on change.
    void setValue(int value);
    /// Set the single-step size (>= 1).
    void setSingleStep(int step) noexcept;
    /// Set the page-step size (>= 1).
    void setPageStep(int step) noexcept;
    /// Step by `steps` single steps; saturates to [min, max] in 64 bits.
    void stepBy(int steps);

    /// Semantic event: emitted when the value changes.
    crisp::event::CtHandlerToken onValueChanged(
        crisp::event::CtHandler<crisp::input::CtValueChangedPayload> handler,
        std::string_view name = {}) {
        return bindValueChangedHandler(std::move(handler), name);
    }
    /// Semantic event: emitted on drag moves only (never on track clicks).
    crisp::event::CtHandlerToken onSliderMoved(
        crisp::event::CtHandler<crisp::input::CtSliderMovedPayload> handler,
        std::string_view name = {}) {
        return bindSliderMovedHandler(std::move(handler), name);
    }

protected:
    CtAbstractSlider(const std::shared_ptr<CtWidgetBase>& parent,
                     Orientation orientation, int min, int max, int value,
                     int singleStep, int pageStep);

    /// Clamp a value into [min, max] without signed overflow.
    int clampValue(int v) const noexcept;

    /// Apply a value change; emits M then V for a drag, V alone otherwise.
    void setValueInternal(int value, bool dragged);

    /// Concrete subclass supplies the widget-local thumb geometry.
    virtual CtRect thumbRectLocal(const CtRect& rect) const noexcept = 0;

    /// Key stepping (Arrow = singleStep, Page = pageStep, Home/End = bounds).
    void onKeyInput(const crisp::input::CtKeyPayload& payload) override;

private:
    /// Apply an absolute delta saturated into [min, max] in 64 bits.
    void stepByDelta(std::int64_t delta);
    Orientation m_orientation = Orientation::kHorizontal;
    int m_min = 0;
    int m_max = 100;
    int m_value = 0;
    int m_singleStep = 1;
    int m_pageStep = 10;
};

} // namespace crisp::ui
