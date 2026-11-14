// ct_check_box.cpp - UI6 checkbox implementation (crisp::ui).
//
// The checked-state machine is PURE logic (no platform calls): the toggle
// happens from the onMouseInput hook (CtWidgetBase::dispatchInput forwards
// the raw mouse payload after the disabled gate). Painting asks the style
// (UI5 P3). Authoritative spec: docs/ui/10-ui6-architecture.md section 3.1.

#include "ct_check_box.h"

#include <utility>

#include "ct_paint_backend.h" // CtPaintBackend (paint surface)
#include "ct_painter.h"       // CtPainter (begin/fillRect/drawText)
#include "ct_style.h"         // CtStyle / CtExtendedControlStyle (paint)
#include "ct_style_basic.h"   // defaultStyle() (UI5)

namespace crisp::ui {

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
    if (!assertSameThread())
        return;
    if (m_checked == checked)
        return;
    setCheckedInternal(checked);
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
    const int styled = effectiveStyle().extendedControlStyle(*this)
                           .checkBoxBoxSizePx;
    return styled > 0 ? styled : kCheckBoxBoxSizePx;
}

CtRect CtCheckBox::boxRect(const CtRect& rect) const noexcept {
    // Widget-local rect: the box sits at the left of the content area
    // (after the style's horizontal frame) and is vertically centered.
    const CtSize frame = effectiveStyle().sizeHint(*this);
    const int size = boxSize();
    return CtRect{rect.x + frame.width / 2,
                  rect.y + (rect.height - size) / 2, size, size};
}

void CtCheckBox::onMouseInput(const crisp::input::CtMousePayload& payload) {
    // A press inside the BOX toggles the checked state (section 3.1).
    // Coordinates are widget-local, and the hit-test uses the very same
    // boxRect() the painter uses — so a style-chosen box size moves both
    // the ink and the clickable area together.
    if (payload.action != crisp::input::CtMouseAction::kPress)
        return;
    if (!localHitTest(payload.x, payload.y))
        return;
    const CtRect local{0, 0, geometry().width, geometry().height};
    if (!boxRect(local).contains(payload.x, payload.y))
        return; // press outside the box: not a toggle
    setCheckedInternal(!m_checked);
}

void CtCheckBox::setCheckedInternal(bool next) {
    if (m_checked == next)
        return;
    m_checked = next;
    markDamage(geometry());
    crisp::input::CtToggledPayload payload;
    payload.checked = m_checked;
    emitSemantic(payload);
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
    // box + check mark come from the style's extendedControlStyle
    // (U6-D6); the label text from the regular text palette. The painter
    // is owned by the backing store (WARN-2 ruling); already active.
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

    // The box: a checkBoxBoxSizePx square at the left of the content area,
    // vertically centered on the line. The content area starts after the
    // style's horizontal frame (padding+border, WARN-1 - same inset rule
    // as CtLineEdit's text origin).
    // The box geometry comes from boxRect() — the same rect the hit-test
    // uses (section 3.1: ink and clickable area cannot diverge).
    const CtRect box = boxRect(rect);
    const int boxEdge = box.width;
    painter.fillRect(box, ext.checkBoxBoxFill);
    painter.fillRect(CtRect{box.x, box.y, box.width, 1}, ext.checkBoxBoxBorder);
    painter.fillRect(CtRect{box.x, box.bottom() - 1, box.width, 1}, ext.checkBoxBoxBorder);
    painter.fillRect(CtRect{box.x, box.y, 1, box.height}, ext.checkBoxBoxBorder);
    painter.fillRect(CtRect{box.right() - 1, box.y, 1, box.height}, ext.checkBoxBoxBorder);

    // The check mark (a solid inner square when checked).
    if (m_checked) {
        // The mark inset scales with the box so a smaller style box still
        // shows a visible mark (3px at the default 16px box).
        const int inset = boxEdge / 5;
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
