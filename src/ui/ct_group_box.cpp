// ct_group_box.cpp - UI8 W1-b CtGroupBox implementation (crisp::ui).
// Authoritative spec: docs/ui/20-ui8-atomic-widgets-architecture.md sec. 4.

#include "ct_group_box.h"

#include <algorithm>
#include <climits>
#include <cstdint>
#include <utility>

#include "ct_paint_backend.h"
#include "ct_painter.h"
#include "ct_paint_types.h" // kFixedCharWidthPx
#include "ct_style.h"
#include "ct_style_basic.h"   // defaultStyle() (UI5)

namespace crisp::ui {
namespace {

/// Saturate a 64-bit layout result into int (no implementation-defined
/// size_t->int narrowing, no signed overflow in title metrics).
int saturateInt(std::int64_t v) noexcept {
    if (v > INT_MAX)
        return INT_MAX;
    if (v < INT_MIN)
        return INT_MIN;
    return static_cast<int>(v);
}

/// Title width in fixed-metric glyph cells, saturated to int.
int titleWidthPx(const std::u16string& title) noexcept {
    return saturateInt(static_cast<std::int64_t>(title.size()) *
                       kFixedCharWidthPx);
}

} // namespace (anonymous)

std::shared_ptr<CtGroupBox> CtGroupBox::create(
    const std::shared_ptr<CtWidgetBase>& parent, std::u16string title,
    bool checkable) {
    return CtWidgetBase::createWidget<CtGroupBox>(parent, std::move(title),
                                                  checkable);
}

CtGroupBox::CtGroupBox(const std::shared_ptr<CtWidgetBase>& parent,
                       std::u16string title, bool checkable)
    : CtWidgetBase(parent),
      m_title(std::move(title)),
      m_checkable(checkable) {}

void CtGroupBox::setTitle(std::u16string title) {
    if (!assertSameThread() || m_title == title)
        return;
    m_title = std::move(title);
    markDamage(geometry());
}

void CtGroupBox::setCheckable(bool checkable) {
    if (!assertSameThread() || m_checkable == checkable)
        return;
    m_checkable = checkable;
    if (!checkable && m_checked)
        setCheckedInternal(false);
    markDamage(geometry());
}

void CtGroupBox::setChecked(bool checked) {
    if (!assertSameThread() || !m_checkable || m_checked == checked)
        return;
    setCheckedInternal(checked);
}

void CtGroupBox::setCheckedInternal(bool checked) {
    m_checked = checked;
    markDamage(geometry());
    crisp::input::CtToggledPayload payload;
    payload.checked = checked;
    emitSemantic(payload);
}

void CtGroupBox::onMouseInput(const crisp::input::CtMousePayload& payload) {
    if (payload.action != crisp::input::CtMouseAction::kPress)
        return;
    if (!m_checkable || !localHitTest(payload.x, payload.y))
        return;
    if (!kGroupBoxIndicatorRect.contains(payload.x, payload.y))
        return;
    setCheckedInternal(!m_checked);
}

CtSize CtGroupBox::sizeHint(CtPaintBackend& backend) const noexcept {
    (void)backend;
    const CtSize frame = effectiveStyle().sizeHint(*this);
    const int titleW = titleWidthPx(m_title);
    const int lead = m_checkable ? kGroupBoxIndicatorRect.right() + 4 : 4;
    return CtSize{saturateInt(static_cast<std::int64_t>(lead) + titleW + 4 +
                              frame.width),
                  saturateInt(static_cast<std::int64_t>(
                                  kGroupBoxIndicatorRect.bottom()) +
                              4 + frame.height)};
}

void CtGroupBox::paint(CtPainter& painter, const CtRect& rect) const {
    if (rect.isEmpty())
        return;
    const CtStyle& s = effectiveStyle();
    const CtColor border = s.borderColor(*this);
    const CtColor text = s.textColor(*this);
    const int lead = m_checkable ? kGroupBoxIndicatorRect.right() + 4 : 4;
    const int titleRight = saturateInt(std::min<std::int64_t>(
        rect.right(), static_cast<std::int64_t>(rect.x) + lead +
                          titleWidthPx(m_title) + 4));
    const int y = rect.y + 2;
    // Top border split around the title (and indicator).
    if (titleRight > rect.x)
        painter.fillRect(CtRect{rect.x, y, titleRight - rect.x, 1}, border);
    if (titleRight < rect.right())
        painter.fillRect(
            CtRect{titleRight, y, rect.right() - titleRight, 1}, border);
    painter.fillRect(CtRect{rect.x, rect.bottom() - 1, rect.width, 1}, border);
    painter.fillRect(CtRect{rect.x, y, 1, rect.height - 2}, border);
    painter.fillRect(CtRect{rect.right() - 1, y, 1, rect.height - 2}, border);
    if (!m_title.empty())
        painter.drawText(CtPoint{rect.x + lead, y + 2}, m_title,
                         CtFont{}, text);
    if (!m_checkable)
        return;
    const CtRect ind{rect.x + kGroupBoxIndicatorRect.x,
                     rect.y + kGroupBoxIndicatorRect.y,
                     kGroupBoxIndicatorRect.width,
                     kGroupBoxIndicatorRect.height};
    painter.fillRect(ind, s.backgroundColor(*this));
    painter.drawLine(CtPoint{ind.x, ind.y},
                     CtPoint{ind.right() - 1, ind.y}, border, 1);
    painter.drawLine(CtPoint{ind.x, ind.bottom() - 1},
                     CtPoint{ind.right() - 1, ind.bottom() - 1}, border, 1);
    painter.drawLine(CtPoint{ind.x, ind.y},
                     CtPoint{ind.x, ind.bottom() - 1}, border, 1);
    painter.drawLine(CtPoint{ind.right() - 1, ind.y},
                     CtPoint{ind.right() - 1, ind.bottom() - 1}, border, 1);
    if (m_checked) {
        painter.drawLine(CtPoint{ind.x + 3, ind.y + 8},
                         CtPoint{ind.x + 6, ind.bottom() - 4}, text, 2);
        painter.drawLine(CtPoint{ind.x + 6, ind.bottom() - 4},
                         CtPoint{ind.right() - 3, ind.y + 3}, text, 2);
    }
}

} // namespace crisp::ui
