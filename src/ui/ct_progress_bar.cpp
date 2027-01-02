// ct_progress_bar.cpp - UI8 W1-b CtProgressBar implementation (crisp::ui).
// Authoritative spec: docs/ui/20-ui8-atomic-widgets-architecture.md sec. 4.

#include "ct_progress_bar.h"

#include <algorithm>
#include <utility>

#include "ct_paint_backend.h"
#include "ct_painter.h"
#include "ct_style.h"
#include "ct_style_basic.h"   // defaultStyle() (UI5)

namespace crisp::ui {

std::shared_ptr<CtProgressBar> CtProgressBar::create(
    const std::shared_ptr<CtWidgetBase>& parent, int min, int max, int value) {
    return CtWidgetBase::createWidget<CtProgressBar>(parent, min, max, value);
}

CtProgressBar::CtProgressBar(const std::shared_ptr<CtWidgetBase>& parent,
                             int min, int max, int value)
    : CtWidgetBase(parent) {
    if (min > max)
        std::swap(min, max);
    m_min = min;
    m_max = max;
    const std::int64_t v = value;
    m_value = static_cast<int>(v < min ? min : (v > max ? max : v));
}

void CtProgressBar::setRange(int min, int max) {
    if (!assertSameThread())
        return;
    if (min > max)
        std::swap(min, max);
    if (min == m_min && max == m_max)
        return;
    m_min = min;
    m_max = max;
    const std::int64_t v = m_value;
    const int clamped = static_cast<int>(
        v < min ? min : (v > max ? max : v));
    setValue(clamped);
    markDamage(geometry());
}

void CtProgressBar::setValue(int value) {
    if (!assertSameThread())
        return;
    const std::int64_t v = value;
    const int clamped = static_cast<int>(
        v < m_min ? m_min : (v > m_max ? m_max : v));
    if (clamped == m_value)
        return;
    m_value = clamped;
    markDamage(geometry());
    crisp::input::CtValueChangedPayload payload;
    payload.value = m_value;
    emitSemantic(payload);
}

void CtProgressBar::setTextVisible(bool visible) noexcept {
    if (!assertSameThread() || m_textVisible == visible)
        return;
    m_textVisible = visible;
    markDamage(geometry());
}

std::u16string CtProgressBar::percentageText() const noexcept {
    const std::int64_t span = static_cast<std::int64_t>(m_max) - m_min;
    std::int64_t pct = 100;
    if (span > 0) {
        const std::int64_t rel =
            static_cast<std::int64_t>(m_value) - m_min;
        pct = (rel * 100 + span / 2) / span; // half away from zero
        pct = std::min<std::int64_t>(100, std::max<std::int64_t>(0, pct));
    } else if (m_value <= m_min) {
        pct = 0;
    }
    char digits[8];
    int n = 0;
    if (pct == 0) {
        digits[n++] = '0';
    } else {
        char tmp[8];
        int m = 0;
        while (pct > 0) {
            tmp[m++] = static_cast<char>('0' + pct % 10);
            pct /= 10;
        }
        while (m > 0)
            digits[n++] = tmp[--m];
    }
    digits[n++] = '%';
    return std::u16string(digits, digits + n);
}

CtSize CtProgressBar::sizeHint(CtPaintBackend& backend) const noexcept {
    (void)backend;
    const CtSize frame = effectiveStyle().sizeHint(*this);
    return CtSize{100 + frame.width, 16 + frame.height};
}

void CtProgressBar::paint(CtPainter& painter, const CtRect& rect) const {
    if (rect.isEmpty())
        return;
    const CtStyle& s = effectiveStyle();
    const CtColor fill = s.borderColor(*this);
    painter.fillRect(rect, s.backgroundColor(*this));
    const std::int64_t span = static_cast<std::int64_t>(m_max) - m_min;
    if (span > 0 && m_value > m_min) {
        const std::int64_t rel = m_value - m_min;
        const int w = static_cast<int>(
            (static_cast<std::int64_t>(rect.width) * rel) / span);
        if (w > 0)
            painter.fillRect(CtRect{rect.x, rect.y, w, rect.height}, fill);
    }
    if (m_textVisible)
        painter.drawText(CtPoint{rect.x + 2, rect.y + 12}, percentageText(),
                         CtFont{}, s.textColor(*this));
}

} // namespace crisp::ui
