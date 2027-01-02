// ct_abstract_slider.cpp - UI8 W1-b CtAbstractSlider implementation.
// Authoritative spec: docs/ui/20-ui8-atomic-widgets-architecture.md sec. 4.

#include "ct_abstract_slider.h"

#include <algorithm>
#include <utility>

namespace crisp::ui {

CtAbstractSlider::CtAbstractSlider(
    const std::shared_ptr<CtWidgetBase>& parent, Orientation orientation,
    int min, int max, int value, int singleStep, int pageStep)
    : CtWidgetBase(parent), m_orientation(orientation) {
    if (min > max)
        std::swap(min, max);
    m_min = min;
    m_max = max;
    m_value = clampValue(value);
    m_singleStep = std::max(1, singleStep);
    m_pageStep = std::max(1, pageStep);
}

int CtAbstractSlider::clampValue(int v) const noexcept {
    const std::int64_t x = v;
    if (x < m_min)
        return m_min;
    if (x > m_max)
        return m_max;
    return v;
}

void CtAbstractSlider::setRange(int min, int max) {
    if (!assertSameThread())
        return;
    if (min > max)
        std::swap(min, max);
    if (min == m_min && max == m_max)
        return;
    m_min = min;
    m_max = max;
    setValueInternal(clampValue(m_value), false);
}

void CtAbstractSlider::setValue(int value) {
    if (!assertSameThread())
        return;
    setValueInternal(clampValue(value), false);
}

void CtAbstractSlider::setSingleStep(int step) noexcept {
    if (assertSameThread())
        m_singleStep = std::max(1, step);
}

void CtAbstractSlider::setPageStep(int step) noexcept {
    if (assertSameThread())
        m_pageStep = std::max(1, step);
}

void CtAbstractSlider::stepBy(int steps) {
    if (!assertSameThread())
        return;
    stepByDelta(static_cast<std::int64_t>(m_singleStep) * steps);
}

void CtAbstractSlider::stepByDelta(std::int64_t delta) {
    if (!assertSameThread())
        return;
    const std::int64_t next = static_cast<std::int64_t>(m_value) + delta;
    const std::int64_t lo = m_min;
    const std::int64_t hi = m_max;
    const std::int64_t clamped = next < lo ? lo : (next > hi ? hi : next);
    setValueInternal(static_cast<int>(clamped), false);
}

void CtAbstractSlider::onKeyInput(
    const crisp::input::CtKeyPayload& payload) {
    if (!isKeyPress(payload))
        return;
    switch (payload.key) {
    case crisp::input::CtKeyButton::kArrowUp:
    case crisp::input::CtKeyButton::kArrowLeft:
        stepByDelta(-m_singleStep);
        break;
    case crisp::input::CtKeyButton::kArrowDown:
    case crisp::input::CtKeyButton::kArrowRight:
        stepByDelta(m_singleStep);
        break;
    case crisp::input::CtKeyButton::kPageUp:
        stepByDelta(-m_pageStep);
        break;
    case crisp::input::CtKeyButton::kPageDown:
        stepByDelta(m_pageStep);
        break;
    case crisp::input::CtKeyButton::kHome:
        setValueInternal(m_min, false);
        break;
    case crisp::input::CtKeyButton::kEnd:
        setValueInternal(m_max, false);
        break;
    default:
        break;
    }
}

void CtAbstractSlider::setValueInternal(int value, bool dragged) {
    if (m_value == value)
        return;
    m_value = value;
    markDamage(geometry());
    if (dragged) {
        crisp::input::CtSliderMovedPayload moved;
        moved.value = value;
        emitSemantic(moved);
    }
    crisp::input::CtValueChangedPayload changed;
    changed.value = value;
    emitSemantic(changed);
}

} // namespace crisp::ui
