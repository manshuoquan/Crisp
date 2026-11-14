// ct_combo_box.cpp - UI6 combo box implementation (crisp::ui).
//
// Explicit kClosed/kOpen state (U6-D5: the drop-down list is a set of
// CHILD widgets of the combo - no platform popup). The open list is a
// simple vertical column of child widgets (U6-D4: NO scroll container);
// item rows are plain CtWidgetBase children hit-tested via childAt +
// coordinate translation (OQ#4). Keyboard selection requires the combo to
// be focusable + in the focus chain (O4 section 3.2). External-click-to-close is
// explicitly NOT in scope (U6-D7). Authoritative spec:
// docs/ui/10-ui6-architecture.md section 3.3.

#include "ct_combo_box.h"

#include <algorithm>
#include <utility>

#include "ct_paint_backend.h" // CtPaintBackend (paint surface)
#include "ct_painter.h"       // CtPainter (begin/fillRect/drawText)
#include "ct_style.h"         // CtStyle / CtExtendedControlStyle (paint)
#include "ct_style_basic.h"   // defaultStyle() (UI5)

namespace crisp::ui {

std::shared_ptr<CtComboBox> CtComboBox::create(
    const std::shared_ptr<CtWidgetBase>& parent, std::u16string placeholder) {
    // P5 sanctioned factory (see CtPushButton::create).
    return CtWidgetBase::createWidget<CtComboBox>(parent,
                                                  std::move(placeholder));
}

CtComboBox::CtComboBox(const std::shared_ptr<CtWidgetBase>& parent,
                       std::u16string placeholder)
    : CtWidgetBase(parent), m_placeholder(std::move(placeholder)) {}

void CtComboBox::addItem(std::u16string text) {
    if (!assertSameThread())
        return;
    m_items.push_back(std::move(text));
    // Rebuild the item children (the list reflects the items exactly).
    rebuildItemChildren();
    markDamage(geometry());
}

std::u16string_view CtComboBox::itemText(int i) const noexcept {
    if (i < 0 || i >= static_cast<int>(m_items.size()))
        return {};
    return m_items[static_cast<std::size_t>(i)];
}

std::u16string_view CtComboBox::currentText() const noexcept {
    return itemText(m_currentIndex);
}

void CtComboBox::setCurrentIndex(int index) {
    if (!assertSameThread())
        return;
    const int clamped =
        index < -1 ? -1 : (index >= itemCount() ? itemCount() - 1 : index);
    if (clamped == m_currentIndex)
        return;
    m_currentIndex = clamped;
    markDamage(geometry());
}

void CtComboBox::setOpen(bool open) noexcept {
    if (!assertSameThread())
        return;
    if (open && m_items.empty())
        return; // open is a no-op with zero items (contract)
    if (open == (m_openState == OpenState::kOpen))
        return;
    // The damage must cover the OLD extent (the rows drawn while open).
    markDamage(geometry());
    m_openState = open ? OpenState::kOpen : OpenState::kClosed;
    for (const auto& child : m_itemChildrenStrong) {
        if (child)
            child->setVisible(open);
    }
    // Section 3.3: the OPEN combo's geometry is temporarily EXPANDED to
    // header + drop list. This is what makes the drop rows reachable by the
    // owner's hit-test (root->childAt): a header-only rect would route every
    // press below the header to some other widget. Folding restores the
    // header-only rect.
    applyOpenGeometry(open);
    // Repaint the whole (new) extent: header AND drop area.
    markDamage(geometry());
}

void CtComboBox::setGeometry(const CtRect& rect) {
    if (!assertSameThread())
        return;
    // Remember the OWNER-provided (header-only) rect: applyOpenGeometry()
    // derives the expanded extent from it.
    m_headerRect = rect;
    // Apply the CURRENT extent: while the list is open the widget keeps the
    // expanded geometry (an owner relayout must not collapse the rows).
    applyOpenGeometry(m_openState == OpenState::kOpen);
}

void CtComboBox::onMouseInput(const crisp::input::CtMousePayload& payload) {
    // Contract (section 3.3): a press on the HEADER toggles kClosed/kOpen; a
    // press on an OPEN list row commits that row. Coordinates are
    // widget-local (crisp::input contract); the drop rows extend BELOW the
    // combo's own rect, so the open-state hit-test walks the children
    // (childAt, parent-local geometries) instead of localHitTest.
    if (payload.action != crisp::input::CtMouseAction::kPress)
        return;

    // The header band is the top headerHeight() px of the widget rect. The
    // open extent includes the rows, so localHitTest covers them too.
    const bool inHeader = payload.y >= 0 && payload.y < headerHeight() &&
                          payload.x >= 0 && payload.x < geometry().width;
    if (inHeader) {
        // Toggle: closed -> open, open -> closed (the contract says a
        // header press flips the state). Closing uses the same fold
        // path as Escape.
        setOpen(m_openState == OpenState::kClosed);
        return;
    }

    if (m_openState == OpenState::kClosed)
        return; // a press outside the header while closed: no-op

    const auto hit = childAt(payload.x, payload.y);
    if (!hit)
        return; // press outside any item (e.g. below the list): no-op
    // Find the item index owning `hit` (identity match on the strong
    // child list).
    const int idx = indexOfChild(hit.get());
    if (idx < 0)
        return;
    setCurrentIndex(idx);
    commitSelection();
}

void CtComboBox::onKeyInput(const crisp::input::CtKeyPayload& payload) {
    // Keyboard selection (requires the combo to be focusable + in the
    // focus chain, O4 section 3.2: non-Tab keys route only to the chain's
    // current widget). Only PRESS legs act.
    if (!isKeyPress(payload))
        return;

    switch (payload.key) {
    case crisp::input::CtKeyButton::kArrowDown:
        if (m_items.empty())
            return;
        setCurrentIndex(
            (m_currentIndex + 1) % static_cast<int>(m_items.size()));
        break;
    case crisp::input::CtKeyButton::kArrowUp: {
        if (m_items.empty())
            return;
        const int n = static_cast<int>(m_items.size());
        const int next = m_currentIndex <= 0 ? n - 1 : m_currentIndex - 1;
        setCurrentIndex(next);
        break;
    }
    case crisp::input::CtKeyButton::kEnter:
        commitSelection(); // confirm the current index + close
        break;
    case crisp::input::CtKeyButton::kEscape:
        setOpen(false); // cancel: close without changing the selection
        break;
    default:
        break; // non-navigation key: no-op
    }
}

void CtComboBox::setFocusFlag(bool focused) noexcept {
    // UI6 section 3.3: focus loss CLOSES the drop-down (Tab leaves via the focus
    // chain - the keyboard "close" path, U6-D7's sanctioned close list).
    // The base records the kFocusIn/kFocusOut trace; the combo folds the
    // list WITHOUT emitting a semantic event (focus loss is not a
    // selection change).
    const bool wasFocused = hasFocus();
    CtWidgetBase::setFocusFlag(focused);
    if (wasFocused && !focused && m_openState == OpenState::kOpen) {
        // Fold through setOpen(): ONE fold path, so the damage covers the
        // drop area and the geometry shrinks back (section 3.3). No
        // semantic event is emitted (focus loss is not a selection change).
        setOpen(false);
    }
}

void CtComboBox::commitSelection() {
    // Emit the semantic event ONLY when a valid item is selected.
    if (m_currentIndex < 0 || m_currentIndex >= itemCount())
        return;
    crisp::input::CtSelectionChangedPayload payload;
    payload.index = m_currentIndex;
    payload.text = std::u16string(itemText(m_currentIndex));
    emitSemantic(payload);
    setOpen(false);
}

void CtComboBox::rebuildItemChildren() {
    // Rebuild the item child widgets: ONE plain CtWidgetBase child per
    // item (they carry no logic - the combo's onMouseInput routes their
    // presses; they exist so childAt + painting render the list rows).
    // The combo OWNS the strong refs (m_itemChildrenStrong) and the tree
    // stores the weak refs (P5: external strong owners hold the tree
    // alive). Rebuild is a full reset (addItem is a user action, not a
    // hot path).
    for (const auto& child : m_itemChildrenStrong) {
        if (child)
            child->setParent({}); // detach (the combo is being rebuilt)
    }
    m_itemChildrenStrong.clear();
    m_itemChildrenStrong.reserve(m_items.size());
    for (std::size_t i = 0; i < m_items.size(); ++i) {
        // P5 sanctioned factory: the item rows are children of the combo.
        // The parent handle is derived from CtReceiver::shared_from_this()
        // (the only enabled shared-from-this base - CtWidgetBase never
        // adds a second one, see ct_widget_base.h) and cast back to the
        // widget type (the object IS a CtWidgetBase: it is this combo).
        std::shared_ptr<CtWidgetBase> self =
            std::static_pointer_cast<CtWidgetBase>(shared_from_this());
        if (!self)
            return; // not factory-constructed: no tree to attach to
        auto row = CtWidgetBase::create(self);
        row->setVisible(m_openState == OpenState::kOpen);
        // The drop-down geometry: each row starts at headerH + i * rowH
        // (full width) with height rowH - placed by the COMBO (the item
        // children have no layout of their own; the combo places them at
        // addItem/setGeometry time).
        row->setGeometry(CtRect{0, headerHeight() +
                                       static_cast<int>(i) * kComboBoxDropItemHeightPx,
                                geometry().width, kComboBoxDropItemHeightPx});
        m_itemChildrenStrong.push_back(std::move(row));
    }
}

int CtComboBox::dropHeight() const noexcept {
    return static_cast<int>(m_items.size()) * kComboBoxDropItemHeightPx;
}

void CtComboBox::applyOpenGeometry(bool open) {
    // Section 3.3: open = header + drop list; closed = header only. The
    // owner's rect is the header rect (it lays the combo out like any other
    // single-line control); the expanded extent is derived from it.
    //
    // KNOWN-EXTENT RULE: m_headerRect is only trusted once setGeometry ran.
    // Without it there is exactly ONE known rect — whatever geometry()
    // holds — and it must be treated as the header rect (a close before any
    // owner layout would otherwise re-apply the EXPANDED rect as "base" and
    // never shrink back).
    if (m_headerRect.width > 0 || m_headerRect.height > 0) {
        CtWidgetBase::setGeometry(open
                                      ? CtRect{m_headerRect.x, m_headerRect.y,
                                               m_headerRect.width,
                                               m_headerRect.height +
                                                   dropHeight()}
                                      : m_headerRect);
    } else if (!open) {
        // No owner layout yet: shrink the header band back out of the
        // current rect (it currently holds the expanded extent).
        const CtRect cur = geometry();
        const int headerH = cur.height - dropHeight();
        CtWidgetBase::setGeometry(CtRect{cur.x, cur.y, cur.width,
                                        headerH > 0 ? headerH : cur.height});
    }
    // Re-place the rows inside the (possibly new) extent.
    const int w = geometry().width;
    for (std::size_t i = 0; i < m_itemChildrenStrong.size(); ++i) {
        if (m_itemChildrenStrong[i])
            m_itemChildrenStrong[i]->setGeometry(
                CtRect{0, headerHeight() +
                               static_cast<int>(i) * kComboBoxDropItemHeightPx,
                       w, kComboBoxDropItemHeightPx});
    }
}

CtSize CtComboBox::sizeHint(CtPaintBackend& backend) const noexcept {
    // U6-D6 formula: frame + the LONGEST item's text metrics + arrow
    // width + gap.
    const CtStyle& s = effectiveStyle();
    const CtSize frame = s.sizeHint(*this);
    int maxTextWidth = 0;
    for (const auto& item : m_items) {
        CtPaintMetrics metrics;
        if (backend.fontMetrics(CtFont{}, item, metrics))
            maxTextWidth = std::max(maxTextWidth, metrics.width);
    }
    // The arrow width comes from the style (extendedControlStyle, U6-D6);
    // a style leaving the field at its zero default falls back to the
    // shared constant.
    const int styledArrow = s.extendedControlStyle(*this).comboArrowWidthPx;
    const int arrowW = styledArrow > 0 ? styledArrow : kComboBoxArrowWidthPx;
    return CtSize{frame.width + maxTextWidth + arrowW +
                      kComboBoxTextArrowGapPx,
                  frame.height + headerHeight()};
}

void CtComboBox::paint(CtPainter& painter, const CtRect& rect) const {
    // The combo paints its own surface by ASKING the style (P3). The
    // header (current item + arrow) is drawn here; the open drop-down
    // list rows are the item children (each painted by its own paint
    // pass - this widget paints the header + the drop background only).
    const CtStyle& s = effectiveStyle();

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

    // The header text (the current item, or the placeholder).
    const CtSize frame = s.sizeHint(*this);
    const std::u16string_view text =
        m_currentIndex >= 0 ? currentText() : std::u16string_view(m_placeholder);
    CtPaintMetrics metrics;
    if (painter.backend()->fontMetrics(CtFont{}, text, metrics)) {
        const int tx = rect.x + frame.width / 2;
        const int ty = rect.y + (headerHeight() - metrics.height) / 2;
        painter.drawText(CtPoint{tx, ty}, text, CtFont{},
                         s.textColor(*this));
    }

    // The drop-down arrow (a small filled triangle - drawn as two stacked
    // rows approximating a downward triangle in the arrow square).
    if (m_items.empty())
        return;
    const CtExtendedControlStyle ext = s.extendedControlStyle(*this);
    // Arrow box edge from the style (U6-D6), shared-constant fallback.
    const int styledArrow = ext.comboArrowWidthPx;
    const int arrowW = styledArrow > 0 ? styledArrow : kComboBoxArrowWidthPx;
    const int arrowX = rect.right() - frame.width / 2 - arrowW;
    const int arrowY = rect.y + (headerHeight() - arrowW) / 2;
    // A simple downward triangle: fill the arrow square's lower half with
    // the arrow color (UI2 has no polygon primitive - two stacked bars).
    const int half = arrowW / 2;
    painter.fillRect(CtRect{arrowX + half / 2, arrowY + half / 2, half, 1},
                     ext.comboArrow);
    painter.fillRect(CtRect{arrowX, arrowY + half, arrowW, 1}, ext.comboArrow);

    // The OPEN drop-down: the item rows are drawn by the dedicated helper
    // (split out to keep paint() <= 60 lines).
    if (m_openState == OpenState::kOpen)
        paintDropList(painter, rect);
}

void CtComboBox::paintDropList(CtPainter& painter, const CtRect& rect) const {
    // The item rows are drawn HERE (the plain child widgets have no paint
    // of their own - the combo renders the list). Each row is a
    // background band + the item text; the current item row is
    // highlighted with the style's border color.
    const CtStyle& s = effectiveStyle();
    const CtSize frame = s.sizeHint(*this);
    CtPaintMetrics rowMetrics;
    const bool haveMetrics =
        painter.backend()->fontMetrics(CtFont{}, u" ", rowMetrics);
    for (std::size_t i = 0; i < m_items.size(); ++i) {
        const int rowY = rect.y + headerHeight() +
                         static_cast<int>(i) * kComboBoxDropItemHeightPx;
        // The row background: the widget background (the current item row
        // is the style's border color band - a simple highlight).
        painter.fillRect(CtRect{rect.x, rowY, rect.width,
                                kComboBoxDropItemHeightPx},
                         (static_cast<int>(i) == m_currentIndex)
                             ? s.borderColor(*this)
                             : s.backgroundColor(*this));
        if (!haveMetrics)
            continue;
        const int tx = rect.x + frame.width / 2;
        const int ty = rowY + (kComboBoxDropItemHeightPx - rowMetrics.height) / 2;
        painter.drawText(CtPoint{tx, ty}, m_items[i], CtFont{},
                         s.textColor(*this));
    }
}

int CtComboBox::indexOfChild(const CtWidgetBase* child) const noexcept {
    for (std::size_t i = 0; i < m_itemChildrenStrong.size(); ++i) {
        if (m_itemChildrenStrong[i].get() == child)
            return static_cast<int>(i);
    }
    return -1;
}

} // namespace crisp::ui
