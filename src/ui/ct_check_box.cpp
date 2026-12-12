// ct_check_box.cpp - UI6/UI7 checkbox implementation (crisp::ui).
//
// The check-state machine is PURE logic (no platform calls): transitions
// happen from the onMouseInput hook (CtWidgetBase::dispatchInput forwards
// the raw mouse payload after the disabled gate). Painting asks the style
// (UI5). Authoritative specs: docs/ui/10-ui6-architecture.md section 3.1
// and docs/ui/18-ui7-basic-widgets-architecture.md D2.

#include "ct_check_box.h"

#include <utility>

#include "ct_paint_backend.h" // CtPaintBackend (paint surface)
#include "ct_painter.h"       // CtPainter (begin/fillRect/drawText)
#include "ct_style.h"         // CtStyle / CtExtendedControlStyle (paint)
#include "ct_style_basic.h"   // defaultStyle() (UI5)

namespace crisp::ui {
namespace {

using CtCheckState = crisp::input::CtCheckState;

CtCheckState nextTwoState(CtCheckState current) noexcept {
    return current == CtCheckState::kChecked ? CtCheckState::kUnchecked
                                             : CtCheckState::kChecked;
}

CtCheckState nextTriState(CtCheckState current) noexcept {
    switch (current) {
    case CtCheckState::kUnchecked:
        return CtCheckState::kPartiallyChecked;
    case CtCheckState::kPartiallyChecked:
        return CtCheckState::kChecked;
    case CtCheckState::kChecked:
        return CtCheckState::kUnchecked;
    }
    return CtCheckState::kUnchecked;
}

} // namespace

std::shared_ptr<CtCheckBox> CtCheckBox::create(
    const std::shared_ptr<CtWidgetBase>& parent, std::u16string text) {
    // P5 sanctioned factory: createWidget<W> builds the shared_ptr, sets
    // the weak self-reference and attaches to the tree (the ctor itself
    // must not touch the tree).
    return CtWidgetBase::createWidget<CtCheckBox>(parent, std::move(text));
}

CtCheckBox::CtCheckBox(const std::shared_ptr<CtWidgetBase>& parent,
                       std::u16string text)
    : CtWidgetBase(parent), m_text(std::move(text)) {}

void CtCheckBox::setChecked(bool checked) {
    setCheckState(checked ? CtCheckState::kChecked
                          : CtCheckState::kUnchecked);
}

void CtCheckBox::setCheckState(CtCheckState state) {
    if (!assertSameThread())
        return;
    setCheckStateInternal(state);
}

void CtCheckBox::setTristate(bool enabled) {
    if (!assertSameThread())
        return;
    m_tristate = enabled;
    if (!enabled && m_state == CtCheckState::kPartiallyChecked)
        setCheckStateInternal(CtCheckState::kUnchecked);
}

void CtCheckBox::setText(std::u16string text) {
    if (!assertSameThread())
        return;
    if (m_text == text)
        return;
    m_text = std::move(text);
    markDamage(geometry());
}

int CtCheckBox::boxSize() const noexcept {
    return controlIndicatorSize(*this);
}

CtRect CtCheckBox::boxRect(const CtRect& rect) const noexcept {
    // One shared source for indicator geometry (UI7 D6): hit-test, paint
    // and sizeHint cannot drift apart when the style changes.
    return controlIndicatorRect(*this, rect);
}

CtCheckState CtCheckBox::nextClickState() const noexcept {
    return m_tristate ? nextTriState(m_state) : nextTwoState(m_state);
}

void CtCheckBox::onMouseInput(const crisp::input::CtMousePayload& payload) {
    // A press inside the BOX advances the explicit state machine (UI7 D2).
    // Coordinates are widget-local, and the hit-test uses the very same
    // boxRect() the painter uses — so a style-chosen box size moves both
    // the ink and the clickable area together.
    if (payload.action != crisp::input::CtMouseAction::kPress)
        return;
    if (!localHitTest(payload.x, payload.y))
        return;
    const CtRect local{0, 0, geometry().width, geometry().height};
    if (!boxRect(local).contains(payload.x, payload.y))
        return; // press outside the box: not a state change
    setCheckStateInternal(nextClickState());
}

void CtCheckBox::setCheckStateInternal(CtCheckState next) {
    if (m_state == next)
        return;
    const bool wasChecked = isChecked();
    m_state = next;
    markDamage(geometry());

    // UI7 D2 event order: check-state first, toggled second.
    crisp::input::CtCheckStatePayload statePayload;
    statePayload.state = m_state;
    emitSemantic(statePayload);

    if (isChecked() != wasChecked) {
        crisp::input::CtToggledPayload togglePayload;
        togglePayload.checked = isChecked();
        emitSemantic(togglePayload);
    }
}

CtSize CtCheckBox::sizeHint(CtPaintBackend& backend) const noexcept {
    // U6-D6 formula: box + text gap + text metrics + style frame.
    const CtStyle& s = effectiveStyle();
    const CtSize frame = s.sizeHint(*this);
    const int boxEdge = boxSize();
    CtPaintMetrics metrics;
    if (!backend.fontMetrics(CtFont{}, m_text, metrics))
        return CtSize{}; // no text support: zero hint
    return CtSize{boxEdge + kCheckBoxTextGapPx + metrics.width + frame.width,
                  metrics.height + frame.height};
}

void CtCheckBox::paint(CtPainter& painter, const CtRect& rect) const {
    // The checkbox paints its own surface by ASKING the style (P3). The
    // box + mark come from the style's extendedControlStyle (U6-D6); the
    // label text from the regular text palette. The painter is owned by
    // the backing store (WARN-2 ruling); already active.
    const CtStyle& s = effectiveStyle();
    const CtExtendedControlStyle ext = s.extendedControlStyle(*this);

    // Background + border (regular three-primitive palette).
    painter.fillRect(rect, s.backgroundColor(*this));
    const int bw = s.borderWidth(*this);
    if (bw > 0) {
        const CtColor border = s.borderColor(*this);
        painter.fillRect(CtRect{rect.x, rect.y, rect.width, bw}, border);
        painter.fillRect(CtRect{rect.x, rect.bottom() - bw, rect.width, bw}, border);
        painter.fillRect(CtRect{rect.x, rect.y, bw, rect.height}, border);
        painter.fillRect(CtRect{rect.right() - bw, rect.y, bw, rect.height}, border);
    }

    // The box geometry comes from boxRect() — the same rect the hit-test
    // uses (section 3.1: ink and clickable area cannot diverge).
    const CtRect box = boxRect(rect);
    const int boxEdge = box.width;
    painter.fillRect(box, ext.checkBoxBoxFill);
    painter.fillRect(CtRect{box.x, box.y, box.width, 1}, ext.checkBoxBoxBorder);
    painter.fillRect(CtRect{box.x, box.bottom() - 1, box.width, 1}, ext.checkBoxBoxBorder);
    painter.fillRect(CtRect{box.x, box.y, 1, box.height}, ext.checkBoxBoxBorder);
    painter.fillRect(CtRect{box.right() - 1, box.y, 1, box.height}, ext.checkBoxBoxBorder);

    // The mark: a full inner square when checked, a smaller one when
    // partially checked (UI7 D2). Both reuse the existing checkMark color.
    if (m_state != CtCheckState::kUnchecked && boxEdge > 0) {
        const int inset = m_state == CtCheckState::kChecked ? boxEdge / 5
                                                            : boxEdge / 3;
        const int markLen = boxEdge - 2 * inset;
        if (markLen > 0) {
            painter.fillRect(
                CtRect{box.x + inset, box.y + inset, markLen, markLen},
                ext.checkMark);
        }
    }

    // The label text (right of the gap), vertically centered. The color
    // comes from textColor() - the style maps the widget's enabled flag to
    // kDisabled automatically (a disabled checkbox paints its label grey).
    CtPaintMetrics metrics;
    if (painter.backend()->fontMetrics(CtFont{}, m_text, metrics)) {
        const int tx = box.right() + kCheckBoxTextGapPx;
        const int ty = rect.y + (rect.height - metrics.height) / 2;
        painter.drawText(CtPoint{tx, ty}, m_text, CtFont{},
                         s.textColor(*this));
    }
}

} // namespace crisp::ui
