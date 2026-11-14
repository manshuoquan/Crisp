#pragma once

// ct_combo_box.h - UI6 combo box (crisp::ui).
// EXPLICIT closed/open state (docs/ui/10-ui6-architecture.md section 3.3): the
// collapsed header shows the current item; opening shows a drop-down list
// of the items (children of the combo, U6-D5 - no platform popup). A
// mouse pick or Enter confirmation commits the selection and emits the
// CtSelectionChangedPayload semantic event. External-click-to-close is
// explicitly NOT in scope (U6-D7).
//
// Part of the CRISP project. Pure C++17, zero Qt/Win32 dependency.

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "ct_paint_types.h" // kFixedLineHeightPx (sizeHint text metrics)
#include "ct_extended_style_metrics.h"
#include "ct_widget_base.h"

namespace crisp::ui {
class CtPainter; ///< fwd: paint() takes the owner-provided painter (UI5)

/// (UI6) Fixed drop-down item row height (px) - the PixelBuffer
/// backend's fixed line height (kFixedLineHeightPx = 16) plus the drop
/// area's top/bottom inset (2 * 4): the item children are placed at
/// headerH + i * rowH and drawn with the same height, so the drop-down
/// geometry stays consistent with the drawn rows.
inline constexpr int kComboBoxDropItemHeightPx = kFixedLineHeightPx + 8;

/// (UI6) Combo box - explicit kClosed/kOpen state (U6-D5: the drop-down
/// list is a set of CHILD widgets of the combo; collapsed = hidden,
/// open = visible + sub-layout relayout). NO editable text, NO scroll
/// container (03 section 1). The combo must be focusable + in the focus chain
/// for keyboard selection (O4 section 3.2: non-Tab keys route only to the
/// chain's current widget).
class CtComboBox : public CtWidgetBase {
public:
    /// The explicit open state (U6-D5).
    enum class OpenState : std::uint8_t {
        kClosed, ///< collapsed: header only
        kOpen,   ///< expanded: header + drop-down list (children visible)
    };

    /// Sanctioned factory (P5): create a combo box attached to `parent`.
    static std::shared_ptr<CtComboBox> create(
        const std::shared_ptr<CtWidgetBase>& parent,
        std::u16string placeholder = {});

    /// Constructor used by the factory (P5: ctor must not touch the tree).
    explicit CtComboBox(const std::shared_ptr<CtWidgetBase>& parent,
                        std::u16string placeholder);

    /// Append one item (UTF-16) to the list.
    void addItem(std::u16string text);

    /// Number of items.
    int itemCount() const noexcept { return static_cast<int>(m_items.size()); }

    /// The text of item `i` (empty when out of range).
    /// LIFETIME: the returned view points into the combo's own storage and
    /// is invalidated by the next addItem() (vector reallocation) or by the
    /// combo's destruction - copy it if it must outlive the call.
    std::u16string_view itemText(int i) const noexcept;

    /// The current selection index (0-based; -1 when nothing selected).
    int currentIndex() const noexcept { return m_currentIndex; }

    /// The current selection text (empty when nothing selected).
    /// Same LIFETIME rule as itemText(): invalidated by addItem().
    std::u16string_view currentText() const noexcept;

    /// Set the current index (clamped to [-1, itemCount-1]); does NOT
    /// emit the semantic event (programmatic set; the app owns the
    /// intent). Triggers markDamage.
    void setCurrentIndex(int index);

    /// Semantic event: emitted (typed) when a selection is COMMITTED
    /// (mouse pick or Enter confirmation; docs/ui/10-ui6-architecture.md
    /// section 3.3). The payload carries the index + text.
    crisp::event::CtHandlerToken onSelectionChanged(
        crisp::event::CtHandler<crisp::input::CtSelectionChangedPayload> handler,
        std::string_view name = {}) {
        return bindSelectionChangedHandler(std::move(handler), name);
    }

    /// The current open state (explicit data).
    OpenState openState() const noexcept { return m_openState; }

    /// Open/close the drop-down (markDamage + children visibility +
    /// sub-layout relayout). Open is a no-op with zero items. noexcept: the
    /// focus-loss path (setFocusFlag, also noexcept) folds through here, so
    /// nothing in this function may throw.
    void setOpen(bool open) noexcept;

    /// (UI6) Geometry setter override: after the base updates the rect the
    /// drop-down item rows are re-placed to match (the rows live in the
    /// combo's local coords - they must follow the owner's relayout).
    void setGeometry(const CtRect& rect) override;

    /// (UI6) Preferred size: frame + the LONGEST item's text metrics +
    /// the arrow width + the text-arrow gap (U6-D6 formula).
    CtSize sizeHint(CtPaintBackend& backend) const noexcept override;

    /// Paint the combo into `painter` within `rect` (widget-local): the
    /// header (current item + arrow) when closed; the header + the
    /// drop-down list (children) when open. The painter is PROVIDED by
    /// the owner (backing store - WARN-2 ruling).
    void paint(CtPainter& painter, const CtRect& rect) const;

protected:
    /// (UI6) The combo's mouse-input hook: a press in the closed header
    /// opens the list; a press on an open list item commits the selection
    /// (hit-test via childAt + coordinate translation, OQ#4); the list
    /// item children consume their own presses through dispatchInput.
    void onMouseInput(const crisp::input::CtMousePayload& payload) override;

    /// The combo's key-input hook (requires focusable + in the
    /// focus chain, O4 section 3.2): ArrowUp/ArrowDown move the current index
    /// (no commit), Enter commits + closes, Escape cancels (closes
    /// without changing the selection).
    void onKeyInput(const crisp::input::CtKeyPayload& payload) override;

    /// (UI6) The combo's focus hook (UI6 section 3.3 contract): losing focus
    /// CLOSES the drop-down (Tab leaves via the focus chain - the
    /// keyboard "close" path; setFocusFlag is called by CtFocusChain).
    /// Overridden to observe the kFocusOut transition and fold the list.
    void setFocusFlag(bool focused) noexcept override;

private:
    /// Rebuild the item child widgets (one per item) into `m_itemChildren`
    /// (sanctioned createWidget path; called by addItem/setOpen).
    void rebuildItemChildren();

    /// The index of `child` in the item-children list (-1 when not found).
    int indexOfChild(const CtWidgetBase* child) const noexcept;

    /// The header height (the first drop item's row height).
    int headerHeight() const noexcept { return kComboBoxDropItemHeightPx; }

    /// The drop list height (items x row height).
    int dropHeight() const noexcept;

    /// Apply the open/closed EXTENT to the widget geometry (section 3.3:
    /// open = header + drop list, closed = header only). Derived from the
    /// owner-provided header rect, and it re-places the drop rows.
    void applyOpenGeometry(bool open);

    /// Commit the current index (emit the semantic event) and close.
    void commitSelection();

    /// Draw the OPEN drop-down list (the item rows below the header) into
    /// `painter`. Split out of paint() to keep each function <= 60 lines.
    void paintDropList(CtPainter& painter, const CtRect& rect) const;

    /// The item texts (UTF-16). Not on the hot path (addItem is a user
    /// action).
    std::vector<std::u16string> m_items;
    /// The item child widgets (one per item; weak tree refs, the combo
    /// owns the strong refs in m_itemChildrenStrong - see below).
    std::vector<std::shared_ptr<CtWidgetBase>> m_itemChildrenStrong;
    /// The current selection index (-1 = nothing selected).
    int m_currentIndex = -1;
    /// The explicit open state (U6-D5).
    OpenState m_openState{OpenState::kClosed};
    /// The header placeholder text (shown when nothing is selected).
    std::u16string m_placeholder;
    /// The OWNER-provided rect (header only). geometry() may be temporarily
    /// expanded while the list is open, so the owner rect is kept here.
    CtRect m_headerRect;
};

} // namespace crisp::ui
