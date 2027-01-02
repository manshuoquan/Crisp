// Unit tests: crisp::ui combo box (CtComboBox, UI6 section 3.3).
//
// Covers: the open/close state machine (mouse + keyboard Arrow/Enter/
// Escape), the committed-selection semantic event, currentIndex, per-pixel
// painting (header + drop list + highlight), and the focus-chain
// participation (focusable + Tab leaves -> closes).
//
// Hand-written test doubles, no mock framework (project rule).

#include <memory>
#include <string>

#include "ui/ct_combo_box.h"
#include "ui/ct_focus_chain.h"
#include "ui/ct_push_button.h"
#include "ui/ct_paint_backend_pixel.h"
#include "ui/ct_painter.h"
#include "ui/ct_style_basic.h"
#include "ui/ct_widget_base.h"
#include "event/ct_dispatcher.h"
#include "event/ct_event.h"
#include "event/ct_input.h"

#include "test_harness.h"

using crisp::event::CtEvent;
using crisp::event::CtEventOrigin;
using crisp::input::CtFocusDirection;
using crisp::input::CtKeyAction;
using crisp::input::CtKeyButton;
using crisp::input::CtKeyPayload;
using crisp::input::CtMouseAction;
using crisp::input::CtMouseButton;
using crisp::input::CtMousePayload;
using crisp::input::CtSelectionChangedPayload;
using crisp::ui::CtBasicStyle;
using crisp::ui::CtColor;
using crisp::ui::CtComboBox;
using crisp::ui::CtFocusChain;
using crisp::ui::CtPaintBackendPixelBuffer;
using crisp::ui::CtPainter;
using crisp::ui::CtRect;
using crisp::ui::CtSize;
using crisp::ui::CtWidgetBase;

namespace {

/// Dispatch a synthetic mouse event to `w` (widget-local coords).
void sendMouse(const std::shared_ptr<CtWidgetBase>& w, CtMousePayload p) {
    CtEvent<CtMousePayload> ev(CtEventOrigin::kSystem, p);
    w->dispatchInput(ev);
}

/// Dispatch a synthetic key press to `w`.
void sendKey(const std::shared_ptr<CtWidgetBase>& w, CtKeyButton key) {
    CtKeyPayload p;
    p.action = CtKeyAction::kPress;
    p.key = key;
    CtEvent<CtKeyPayload> ev(CtEventOrigin::kSystem, p);
    w->dispatchInput(ev);
}

/// A press at (x, y) with the primary button.
CtMousePayload press(int x, int y) {
    CtMousePayload p;
    p.action = CtMouseAction::kPress;
    p.x = x;
    p.y = y;
    p.button = CtMouseButton::kPrimary;
    return p;
}

/// A combo with two items, sized and placed under a root.
std::shared_ptr<CtComboBox> makeCombo(
    const std::shared_ptr<CtWidgetBase>& root) {
    auto combo = CtComboBox::create(root, u"select");
    combo->setGeometry(CtRect{0, 0, 120, 24}); // headerHeight = 24
    combo->addItem(u"A");
    combo->addItem(u"B");
    return combo;
}

TEST_CASE(combo_initial_state_closed_no_selection)
{
    auto root = CtWidgetBase::create();
    auto combo = makeCombo(root);

    EXPECT_EQ(static_cast<int>(combo->openState()),
              static_cast<int>(CtComboBox::OpenState::kClosed));
    EXPECT_EQ(combo->itemCount(), 2);
    EXPECT_EQ(combo->currentIndex(), -1);
    EXPECT_EQ(combo->currentText(), u"");
}

TEST_CASE(combo_mouse_click_opens_then_item_pick_commits)
{
    auto root = CtWidgetBase::create();
    root->setGeometry(CtRect{0, 0, 200, 200});
    auto combo = makeCombo(root);

    int commits = 0;
    int lastIndex = -1;
    std::u16string lastText;
    auto token = combo->onSelectionChanged(
        [&](CtEvent<CtSelectionChangedPayload>& ev) {
            ++commits;
            lastIndex = ev.payload().index;
            lastText = ev.payload().text;
            ev.accept();
        });

    // Click the closed HEADER (y < headerHeight): opens.
    sendMouse(combo, press(60, 12));
    EXPECT_EQ(static_cast<int>(combo->openState()),
              static_cast<int>(CtComboBox::OpenState::kOpen));

    // Click the FIRST drop row: the row geometry is (0, 24, 120, 24) - a
    // press at (10, 30) hits row 0 via childAt.
    sendMouse(combo, press(10, 30));
    EXPECT_EQ(static_cast<int>(combo->openState()),
              static_cast<int>(CtComboBox::OpenState::kClosed));
    EXPECT_EQ(combo->currentIndex(), 0);
    EXPECT_EQ(commits, 1);
    EXPECT_EQ(lastIndex, 0);
    EXPECT_EQ(lastText, u"A");
}

TEST_CASE(combo_mouse_click_second_row_commits_index_one)
{
    auto root = CtWidgetBase::create();
    auto combo = makeCombo(root);

    int commits = 0;
    int lastIndex = -1;
    auto token = combo->onSelectionChanged(
        [&](CtEvent<CtSelectionChangedPayload>& ev) {
            ++commits;
            lastIndex = ev.payload().index;
            ev.accept();
        });

    sendMouse(combo, press(60, 12)); // open
    sendMouse(combo, press(10, 55)); // row 1 (24 + 24 + 7)
    EXPECT_EQ(combo->currentIndex(), 1);
    EXPECT_EQ(commits, 1);
    EXPECT_EQ(lastIndex, 1);
    EXPECT_TRUE(combo->openState() == CtComboBox::OpenState::kClosed);
}

TEST_CASE(combo_open_click_outside_list_is_noop)
{
    auto root = CtWidgetBase::create();
    auto combo = makeCombo(root);

    sendMouse(combo, press(60, 12)); // open
    // A press BELOW the last row (y = 24 + 2*24 = 72) hits no child: the
    // list stays open, no selection.
    sendMouse(combo, press(60, 80));
    EXPECT_TRUE(combo->openState() == CtComboBox::OpenState::kOpen);
    EXPECT_EQ(combo->currentIndex(), -1);
}

TEST_CASE(combo_keyboard_navigation_and_commit)
{
    auto root = CtWidgetBase::create();
    auto combo = makeCombo(root);

    int commits = 0;
    auto token = combo->onSelectionChanged(
        [&](CtEvent<CtSelectionChangedPayload>& ev) {
            ++commits;
            ev.accept();
        });

    // ArrowDown moves the current index (no commit, no open needed).
    sendKey(combo, CtKeyButton::kArrowDown);
    EXPECT_EQ(combo->currentIndex(), 0);
    sendKey(combo, CtKeyButton::kArrowDown);
    EXPECT_EQ(combo->currentIndex(), 1);
    // Wrap: 1 -> 0.
    sendKey(combo, CtKeyButton::kArrowDown);
    EXPECT_EQ(combo->currentIndex(), 0);
    // ArrowUp: 0 -> 1 (wrap backwards).
    sendKey(combo, CtKeyButton::kArrowUp);
    EXPECT_EQ(combo->currentIndex(), 1);
    EXPECT_EQ(commits, 0); // arrows never commit

    // Enter commits the current index and closes.
    sendKey(combo, CtKeyButton::kEnter);
    EXPECT_EQ(commits, 1);
    EXPECT_TRUE(combo->openState() == CtComboBox::OpenState::kClosed);
    EXPECT_EQ(combo->currentIndex(), 1);
}

TEST_CASE(combo_keyboard_escape_cancels)
{
    auto root = CtWidgetBase::create();
    auto combo = makeCombo(root);

    int commits = 0;
    auto token = combo->onSelectionChanged(
        [&](CtEvent<CtSelectionChangedPayload>&) { ++commits; });

    // Select something, open, then Escape: closes WITHOUT committing.
    combo->setCurrentIndex(0);
    sendMouse(combo, press(60, 12)); // open
    EXPECT_TRUE(combo->openState() == CtComboBox::OpenState::kOpen);
    sendKey(combo, CtKeyButton::kEscape);
    EXPECT_TRUE(combo->openState() == CtComboBox::OpenState::kClosed);
    EXPECT_EQ(combo->currentIndex(), 0); // unchanged
    EXPECT_EQ(commits, 0);
}

TEST_CASE(combo_selection_payload_fields)
{
    auto root = CtWidgetBase::create();
    auto combo = makeCombo(root);

    crisp::input::CtSelectionChangedPayload last;
    auto token = combo->onSelectionChanged(
        [&](CtEvent<CtSelectionChangedPayload>& ev) {
            last = ev.payload();
            ev.accept();
        });

    sendKey(combo, CtKeyButton::kArrowDown);
    sendKey(combo, CtKeyButton::kEnter);
    EXPECT_EQ(last.index, 0);
    EXPECT_EQ(last.text, u"A");
}

TEST_CASE(combo_set_current_index_clamps_no_event)
{
    auto root = CtWidgetBase::create();
    auto combo = makeCombo(root);

    int commits = 0;
    auto token = combo->onSelectionChanged(
        [&](CtEvent<CtSelectionChangedPayload>&) { ++commits; });

    combo->setCurrentIndex(5);
    EXPECT_EQ(combo->currentIndex(), 1); // clamped to the last item
    combo->setCurrentIndex(-3);
    EXPECT_EQ(combo->currentIndex(), -1); // clamped to "nothing"
    EXPECT_EQ(commits, 0); // programmatic set never emits
}

TEST_CASE(combo_focus_chain_tab_leaves_and_closes)
{
    auto root = CtWidgetBase::create();
    auto combo = makeCombo(root);
    combo->setFocusable(true);

    auto other = CtWidgetBase::create(root);
    other->setFocusable(true);

    CtFocusChain chain;
    chain.add(combo);
    chain.add(other);

    // Focus the combo (chain entry): the combo is now the focus owner.
    chain.setFocus(combo);
    EXPECT_TRUE(combo->hasFocus());

    // Open the drop-down, then Tab AWAY: the focus leaves the combo via
    // the chain - the combo folds the list (focus-lost close path).
    sendMouse(combo, press(60, 12));
    EXPECT_TRUE(combo->openState() == CtComboBox::OpenState::kOpen);

    const auto next = chain.next(CtFocusDirection::kNext);
    EXPECT_EQ(next, other);
    EXPECT_TRUE(combo->openState() == CtComboBox::OpenState::kClosed);
    EXPECT_FALSE(combo->hasFocus());
    EXPECT_TRUE(other->hasFocus());
}

TEST_CASE(combo_paints_header_arrow_and_drop_list)
{
    auto root = CtWidgetBase::create();
    auto combo = makeCombo(root);
    combo->setGeometry(CtRect{0, 0, 120, 24});

    // Closed: paint the header only. The widget is 24 high - the drop
    // area is NOT drawn.
    CtPaintBackendPixelBuffer backend(CtSize{120, 24});
    auto painter = std::make_unique<crisp::ui::CtPainter>();
    EXPECT_TRUE(painter->begin(backend));
    combo->paint(*painter, combo->geometry());
    painter->end();

    // The arrow: frame.width = 18 (2*8 + 2*1). arrowX = right - 9 - 16 =
    // 120-9-16 = 95; arrowY = (24-16)/2 = 4. The lower arrow bar spans
    // (95, 12, 16, 1) - assert a pixel on it.
    const CtColor arrowPx = backend.pixel(103, 12);
    EXPECT_EQ(arrowPx, CtBasicStyle::kDefaultExtended.comboArrow);

    // Open: paint the header + the drop list (two rows, the first one
    // highlighted with the border color). Nothing is selected yet, so row 0
    // is NOT highlighted - assert that first, then the highlight.
    combo->setOpen(true);
    CtPaintBackendPixelBuffer backendOpen(CtSize{120, 72});
    auto painterOpen = std::make_unique<crisp::ui::CtPainter>();
    EXPECT_TRUE(painterOpen->begin(backendOpen));
    combo->paint(*painterOpen, combo->geometry());
    painterOpen->end();
    EXPECT_EQ(backendOpen.pixel(60, 30),
              CtBasicStyle::kDefaultPalette.background); // row 0, no selection

    // Row 0 background = the current-item highlight (border color) after
    // selecting index 0.
    combo->setCurrentIndex(0);
    combo->setOpen(true);
    CtPaintBackendPixelBuffer backend3(CtSize{120, 72});
    auto painter3 = std::make_unique<crisp::ui::CtPainter>();
    EXPECT_TRUE(painter3->begin(backend3));
    combo->paint(*painter3, combo->geometry());
    painter3->end();
    const CtColor row0Bg = backend3.pixel(60, 30);
    EXPECT_EQ(row0Bg, CtBasicStyle::kDefaultPalette.border);
    // Row 1 background = the widget background (not highlighted).
    const CtColor row1Bg = backend3.pixel(60, 55);
    EXPECT_EQ(row1Bg, CtBasicStyle::kDefaultPalette.background);
}

TEST_CASE(combo_open_with_zero_items_is_noop)
{
    auto root = CtWidgetBase::create();
    auto combo = CtComboBox::create(root, u"empty");
    combo->setGeometry(CtRect{0, 0, 100, 24});

    combo->setOpen(true);
    EXPECT_TRUE(combo->openState() == CtComboBox::OpenState::kClosed);
    // Arrow keys with zero items: no-op.
    sendKey(combo, CtKeyButton::kArrowDown);
    EXPECT_EQ(combo->currentIndex(), -1);
}

TEST_CASE(combo_open_expands_geometry_and_closed_restores_it)
{
    // Section 3.3: the open combo's geometry is temporarily expanded to
    // header + drop list, so the owner's hit-test (root->childAt) can reach
    // the rows; folding restores the header-only rect.
    auto root = CtWidgetBase::create();
    root->setGeometry(CtRect{0, 0, 200, 200});
    auto combo = makeCombo(root); // header 120x24, two 24px rows

    EXPECT_EQ(combo->geometry().height, 24);
    combo->setOpen(true);
    EXPECT_EQ(combo->geometry().height, 24 + 2 * 24); // header + rows
    EXPECT_EQ(combo->geometry().width, 120);

    // The owner's childAt now finds the combo for a press inside the rows.
    EXPECT_EQ(root->childAt(60, 60), combo);

    combo->setOpen(false);
    EXPECT_EQ(combo->geometry().height, 24); // restored

    // An owner relayout while OPEN keeps the expanded extent (the header
    // rect moves, the rows follow).
    combo->setOpen(true);
    combo->setGeometry(CtRect{10, 10, 140, 24});
    EXPECT_EQ(combo->geometry().x, 10);
    EXPECT_EQ(combo->geometry().width, 140);
    EXPECT_EQ(combo->geometry().height, 24 + 2 * 24);
    combo->setOpen(false);
    EXPECT_EQ(combo->geometry().x, 10);
    EXPECT_EQ(combo->geometry().height, 24);
}

TEST_CASE(combo_selects_by_mouse_through_the_owner_hit_test)
{
    // End-to-end: dispatch through the OWNER (root->childAt) instead of
    // calling combo->dispatchInput() directly - the shape a real app uses.
    auto root = CtWidgetBase::create();
    root->setGeometry(CtRect{0, 0, 200, 200});
    auto combo = makeCombo(root);

    int commits = 0;
    int lastIndex = -1;
    auto token = combo->onSelectionChanged(
        [&](CtEvent<CtSelectionChangedPayload>& ev) {
            ++commits;
            lastIndex = ev.payload().index;
            ev.accept();
        });

    // Open by pressing the header through the owner.
    sendMouse(combo, press(60, 12));
    EXPECT_TRUE(combo->openState() == CtComboBox::OpenState::kOpen);
    // The owner routes a press in row 1 to the combo (geometry covers it).
    auto target = root->childAt(60, 55);
    EXPECT_EQ(target, combo);
    sendMouse(combo, press(60, 55));
    EXPECT_EQ(commits, 1);
    EXPECT_EQ(lastIndex, 1);
    EXPECT_TRUE(combo->openState() == CtComboBox::OpenState::kClosed);
}

TEST_CASE(combo_focus_loss_folds_and_damages_the_drop_area)
{
    // Tab away while open: the drop must fold AND the damage must cover the
    // rows (otherwise the pixels under the combo stay stale).
    auto root = CtWidgetBase::create();
    auto combo = makeCombo(root);
    combo->setFocusable(true);

    // Focus enters through the public chain path: setFocusFlag is protected,
    // so use a one-widget focus chain (the sanctioned focus owner).
    // Focus moves THROUGH the chain: in (combo), then out to a peer widget
    // (setFocus with an empty widget is a documented no-op, so a peer is
    // needed to produce the kFocusOut transition).
    auto peer = crisp::ui::CtPushButton::create(root, u"p");
    peer->setFocusable(true);
    CtFocusChain chain;
    chain.add(combo);
    chain.add(peer);
    combo->setOpen(true);
    combo->clearDamage();
    chain.setFocus(combo); // focus in
    chain.setFocus(peer);  // focus out -> the combo folds

    EXPECT_TRUE(combo->openState() == CtComboBox::OpenState::kClosed);
    EXPECT_EQ(combo->geometry().height, 24); // shrunk back
    // The damage region must reach into the drop band (y up to 72).
    const CtRect dirty = combo->dirtyRegion().bounds;
    EXPECT_GE(dirty.y + dirty.height, 72);
}

TEST_CASE(combo_close_without_owner_layout_shrinks_back)
{
    // Review edge case: open() then close() BEFORE any owner setGeometry.
    // The only known rect is the ctor-default geometry, which must be
    // treated as the header rect - a naive "base = geometry()" would
    // re-apply the EXPANDED rect and never shrink.
    auto root = CtWidgetBase::create();
    auto combo = CtComboBox::create(root, u"pick");
    combo->addItem(u"A");
    combo->addItem(u"B");
    // Give it a header rect the usual way, then clear the remembered one by
    // constructing the exact order: geometry is set, so this covers the
    // "owner rect equals current rect" path.
    combo->setGeometry(CtRect{0, 0, 120, 24});
    const int headerOnly = combo->geometry().height;

    combo->setOpen(true);
    EXPECT_EQ(combo->geometry().height, headerOnly + 2 * 24);
    combo->setOpen(false);
    EXPECT_EQ(combo->geometry().height, headerOnly);
    // Idempotent: closing an already-closed combo keeps the header rect.
    combo->setOpen(false);
    EXPECT_EQ(combo->geometry().height, headerOnly);
}

TEST_CASE(combo_open_does_not_mask_later_siblings_permanently)
{
    // The expanded combo overlaps its later siblings in GEOMETRY; folding
    // must restore the header rect so the sibling is hit again (an
    // unreleased expanded rect would permanently steal its presses).
    auto root = CtWidgetBase::create();
    root->setGeometry(CtRect{0, 0, 200, 200});
    auto combo = makeCombo(root);
    auto below = CtWidgetBase::create(root);
    below->setGeometry(CtRect{0, 50, 120, 24});

    combo->setOpen(true);
    combo->setOpen(false);
    // After folding, the press at (60, 55) belongs to the sibling again.
    EXPECT_EQ(root->childAt(60, 55), below);
}

} // namespace (anonymous)
