// ct_push_button.cpp — UI4/UI7 push button implementation (crisp::ui).
//
// The state machine is PURE logic (no platform calls): transitions happen
// from the onMouseInput hook (CtWidgetBase::dispatchInput forwards the
// raw mouse payload after the disabled gate). Painting is a thin
// style-driven pass (UI5). Authoritative specs:
// docs/ui/03-rewrite-proposal.md §4.4.2 and
// docs/ui/18-ui7-basic-widgets-architecture.md D3.

#include "ct_push_button.h"

#include <utility>

#include "ct_paint_backend.h" // CtPaintBackend (paint surface)
#include "ct_painter.h"       // CtPainter (begin/fillRect/drawText)
#include "ct_style.h"         // CtStyle (paint queries)
#include "ct_style_basic.h"   // defaultStyle() (UI5)

namespace crisp::ui {

std::shared_ptr<CtPushButton> CtPushButton::create(
    const std::shared_ptr<CtWidgetBase>& parent, std::u16string text) {
    // P5 sanctioned factory: createWidget<W> builds the shared_ptr, sets
    // the weak self-reference and attaches to the tree (the ctor itself
    // must not touch the tree).
    return CtWidgetBase::createWidget<CtPushButton>(parent, std::move(text));
}

CtPushButton::CtPushButton(const std::shared_ptr<CtWidgetBase>& parent,
                           std::u16string text)
    : CtWidgetBase(parent), m_text(std::move(text)) {}

void CtPushButton::setText(std::u16string text) {
    if (!assertSameThread())
        return;
    if (m_text == text)
        return;
    m_text = std::move(text);
    markDamage(geometry());
}

void CtPushButton::setCheckable(bool checkable) {
    if (!assertSameThread())
        return;
    if (m_checkable == checkable)
        return;
    m_checkable = checkable;
    if (!checkable)
        setCheckedInternal(false);
}

void CtPushButton::setChecked(bool checked) {
    if (!assertSameThread())
        return;
    if (!m_checkable)
        return;
    setCheckedInternal(checked);
}

void CtPushButton::setCheckedInternal(bool next) {
    if (m_checked == next)
        return;
    m_checked = next;
    markDamage(geometry());
    crisp::input::CtToggledPayload payload;
    payload.checked = m_checked;
    emitSemantic(payload);
}

void CtPushButton::setEnabled(bool enabled) noexcept {
    if (!assertSameThread())
        return;
    // Explicit disable transition: kPressed -> kNormal (a press never
    // survives disable); kNormal/kHovered -> kDisabled; kDisabled -> the
    // matching enabled state (kNormal). An armed press is disarmed on
    // disable. The orthogonal checked flag is preserved (UI7 D3).
    const CtButtonState before = m_buttonState;
    if (!enabled) {
        m_buttonState = CtButtonState::kDisabled;
        m_armed = false;
    } else if (m_buttonState == CtButtonState::kDisabled) {
        m_buttonState = CtButtonState::kNormal;
    }
    if (m_buttonState != before)
        markDamage(geometry());
    CtWidgetBase::setEnabled(enabled);
}

void CtPushButton::onMouseInput(const crisp::input::CtMousePayload& payload) {
    // The explicit state machine (pure logic, no platform dependency).
    // Coordinates are WIDGET-LOCAL (crisp::input contract) — the local
    // hit test (dual-run O4 fix: hitTest is parent-local; the payload is
    // local, so use localHitTest).
    const bool inside = localHitTest(payload.x, payload.y);

    switch (payload.action) {
    case crisp::input::CtMouseAction::kPress: {
        if (!inside)
            break;
        m_armed = true;
        m_pressX = payload.x;
        m_pressY = payload.y;
        m_pressButton = payload.button.value_or(
            crisp::input::CtMouseButton::kPrimary);
        setState(CtButtonState::kPressed);
        break;
    }
    case crisp::input::CtMouseAction::kRelease: {
        // P2-5 fix: a release without a CHANGED button must not click.
        const bool complete =
            m_armed && inside && payload.button.has_value() &&
            payload.button.value() == m_pressButton;
        m_armed = false;
        if (complete) {
            crisp::input::CtClickPayload click;
            click.x = m_pressX;
            click.y = m_pressY;
            click.button = m_pressButton;
            click.buttons = payload.buttons;
            click.modifiers = payload.modifiers;
            click.timestamp = payload.timestamp;
            emitSemantic(click); // UI7 D3: click BEFORE toggled
            if (m_checkable)
                setCheckedInternal(!m_checked);
        }
        setState(inside ? CtButtonState::kHovered : CtButtonState::kNormal);
        break;
    }
    case crisp::input::CtMouseAction::kMove:
    case crisp::input::CtMouseAction::kDblClick: {
        if (!m_armed) {
            const CtButtonState target =
                inside ? CtButtonState::kHovered : CtButtonState::kNormal;
            setState(target);
        }
        break;
    }
    }
}

void CtPushButton::setState(CtButtonState next) noexcept {
    if (m_buttonState == next)
        return;
    m_buttonState = next;
    markDamage(geometry());
}

CtSize CtPushButton::sizeHint(CtPaintBackend& backend) const noexcept {
    // The text hint + the style's frame contribution (UI5): the backend's
    // font metrics resolve the text size; the style adds its padding.
    const CtStyle& s = effectiveStyle();
    const CtSize frame = s.sizeHint(*this);
    CtPaintMetrics metrics;
    if (!backend.fontMetrics(CtFont{}, m_text, metrics))
        return CtSize{};
    return CtSize{metrics.width + frame.width, metrics.height + frame.height};
}

void CtPushButton::paint(CtPainter& painter, const CtRect& rect) const {
    // The button paints ITS OWN surface by ASKING the style (P3). The
    // painter is owned by the backing store (WARN-2 ruling); it is ALREADY
    // active with the widget-local transform.
    const CtStyle& s = effectiveStyle();

    painter.fillRect(rect, s.backgroundColor(*this));

    const int bw = s.borderWidth(*this);
    if (bw > 0) {
        const CtColor border = s.borderColor(*this);
        painter.fillRect(CtRect{rect.x, rect.y, rect.width, bw}, border);
        painter.fillRect(CtRect{rect.x, rect.bottom() - bw, rect.width, bw}, border);
        painter.fillRect(CtRect{rect.x, rect.y, bw, rect.height}, border);
        painter.fillRect(CtRect{rect.right() - bw, rect.y, bw, rect.height}, border);
    }

    // UI7 D3: checked is an orthogonal flag, drawn as a 2px inner frame.
    // It never changes CtButtonState, so kPressed remains distinguishable.
    if (m_checkable && m_checked) {
        const CtColor border = s.borderColor(*this);
        const CtRect inner{rect.x + 2, rect.y + 2,
                           rect.width - 4, rect.height - 4};
        if (inner.width > 0 && inner.height > 0) {
            painter.fillRect(CtRect{inner.x, inner.y, inner.width, 1}, border);
            painter.fillRect(
                CtRect{inner.x, inner.bottom() - 1, inner.width, 1}, border);
            painter.fillRect(CtRect{inner.x, inner.y, 1, inner.height}, border);
            painter.fillRect(
                CtRect{inner.right() - 1, inner.y, 1, inner.height}, border);
        }
    }

    CtPaintMetrics metrics;
    if (painter.backend()->fontMetrics(CtFont{}, m_text, metrics)) {
        const int tx = rect.x + (rect.width - metrics.width) / 2;
        const int ty = rect.y + (rect.height - metrics.height) / 2;
        painter.drawText(CtPoint{tx, ty}, m_text, CtFont{},
                         s.textColorForState(*this, m_buttonState));
    }
}

} // namespace crisp::ui
