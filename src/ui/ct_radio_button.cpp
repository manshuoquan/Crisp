// ct_radio_button.cpp - UI7 radio button implementation.
// Authoritative spec: docs/ui/18-ui7-basic-widgets-architecture.md D5.

#include "ct_radio_button.h"

#include <utility>

#include "ct_button_group.h"
#include "ct_paint_backend.h"
#include "ct_painter.h"
#include "ct_style.h"
#include "ct_style_basic.h"

namespace crisp::ui {

std::shared_ptr<CtRadioButton> CtRadioButton::create(
    const std::shared_ptr<CtWidgetBase>& parent, std::u16string text,
    const std::shared_ptr<CtButtonGroup>& group) {
    auto radio =
        CtWidgetBase::createWidget<CtRadioButton>(parent, std::move(text));
    if (group)
        radio->setGroup(group);
    return radio;
}

CtRadioButton::CtRadioButton(const std::shared_ptr<CtWidgetBase>& parent,
                             std::u16string text)
    : CtWidgetBase(parent), m_text(std::move(text)) {}

void CtRadioButton::setChecked(bool checked) {
    if (!assertSameThread())
        return;
    if (m_checked == checked)
        return;
    m_checked = checked;
    markDamage(geometry());
    crisp::input::CtToggledPayload payload;
    payload.checked = m_checked;
    emitSemantic(payload);
    if (checked) {
        const std::shared_ptr<CtButtonGroup> group = m_group.lock();
        if (group)
            group->notifyChecked(this);
    }
}

void CtRadioButton::setGroup(const std::shared_ptr<CtButtonGroup>& group) {
    if (!assertSameThread())
        return;
    if (group && !group->isOnThread())
        return;
    const std::shared_ptr<CtRadioButton> self =
        std::static_pointer_cast<CtRadioButton>(shared_from_this());
    if (const std::shared_ptr<CtButtonGroup> old = m_group.lock())
        old->remove(self);
    m_group = group;
    if (group)
        group->add(self);
}

void CtRadioButton::detachGroup(const CtButtonGroup* group) noexcept {
    const std::shared_ptr<CtButtonGroup> current = m_group.lock();
    if (current.get() == group)
        m_group.reset();
}

void CtRadioButton::setText(std::u16string text) {
    if (!assertSameThread())
        return;
    if (m_text == text)
        return;
    m_text = std::move(text);
    markDamage(geometry());
}

void CtRadioButton::onMouseInput(
    const crisp::input::CtMousePayload& payload) {
    if (payload.action != crisp::input::CtMouseAction::kPress)
        return;
    if (!localHitTest(payload.x, payload.y))
        return;
    const CtRect local{0, 0, geometry().width, geometry().height};
    if (!indicatorRect(local).contains(payload.x, payload.y))
        return;
    if (!m_checked)
        setChecked(true); // already-checked press is a deterministic no-op
}

int CtRadioButton::indicatorSize() const noexcept {
    return controlIndicatorSize(*this);
}

CtRect CtRadioButton::indicatorRect(const CtRect& rect) const noexcept {
    return controlIndicatorRect(*this, rect);
}

CtSize CtRadioButton::sizeHint(CtPaintBackend& backend) const noexcept {
    const CtStyle& style = effectiveStyle();
    const CtSize frame = style.sizeHint(*this);
    CtPaintMetrics metrics;
    if (!backend.fontMetrics(CtFont{}, m_text, metrics))
        return CtSize{};
    return CtSize{indicatorSize() + kCheckBoxTextGapPx + metrics.width +
                      frame.width,
                  metrics.height + frame.height};
}

void CtRadioButton::paintIndicator(CtPainter& painter,
                                   const CtRect& rect) const {
    const CtExtendedControlStyle ext =
        effectiveStyle().extendedControlStyle(*this);
    const CtRect box = indicatorRect(rect);
    if (box.width <= 0 || box.height <= 0)
        return;
    painter.fillRect(box, ext.checkBoxBoxFill);

    // UI7 D5: a circle approximated with four fillRect strips (the
    // painter has no ellipse primitive). The center dot is the checked
    // marker and reuses the existing checkMark color.
    const int band = box.width / 5 > 0 ? box.width / 5 : 1;
    if (box.width <= 2 * band || box.height <= 2 * band)
        return;
    const int innerWidth = box.width - 2 * band;
    const int innerHeight = box.height - 2 * band;
    painter.fillRect(
        CtRect{box.x + band, box.y, innerWidth, band}, ext.checkBoxBoxBorder);
    painter.fillRect(CtRect{box.x + band, box.bottom() - band, innerWidth, band},
                     ext.checkBoxBoxBorder);
    painter.fillRect(
        CtRect{box.x, box.y + band, band, innerHeight}, ext.checkBoxBoxBorder);
    painter.fillRect(
        CtRect{box.right() - band, box.y + band, band, innerHeight},
        ext.checkBoxBoxBorder);

    if (m_checked) {
        const int dot = box.width - 4 * band;
        if (dot > 0) {
            painter.fillRect(
                CtRect{box.x + 2 * band, box.y + 2 * band, dot, dot},
                ext.checkMark);
        }
    }
}

void CtRadioButton::paint(CtPainter& painter, const CtRect& rect) const {
    const CtStyle& style = effectiveStyle();
    painter.fillRect(rect, style.backgroundColor(*this));
    const int bw = style.borderWidth(*this);
    if (bw > 0) {
        const CtColor border = style.borderColor(*this);
        painter.fillRect(CtRect{rect.x, rect.y, rect.width, bw}, border);
        painter.fillRect(
            CtRect{rect.x, rect.bottom() - bw, rect.width, bw}, border);
        painter.fillRect(CtRect{rect.x, rect.y, bw, rect.height}, border);
        painter.fillRect(
            CtRect{rect.right() - bw, rect.y, bw, rect.height}, border);
    }
    paintIndicator(painter, rect);

    CtPaintMetrics metrics;
    if (painter.backend()->fontMetrics(CtFont{}, m_text, metrics)) {
        const int tx = indicatorRect(rect).right() + kCheckBoxTextGapPx;
        const int ty = rect.y + (rect.height - metrics.height) / 2;
        painter.drawText(CtPoint{tx, ty}, m_text, CtFont{},
                         style.textColor(*this));
    }
}

} // namespace crisp::ui
