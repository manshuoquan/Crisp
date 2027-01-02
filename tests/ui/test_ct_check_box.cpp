// Unit tests: crisp::ui check box (CtCheckBox, UI6 section 3.1).
//
// Covers: click-toggle full path (pure logic), setChecked, the disabled
// gate, the CtToggledPayload semantic event, per-pixel painting (box /
// check mark / text), and the zero-allocation hot path (click toggle).
//
// Hand-written test doubles, no mock framework (project rule).

#include <atomic>
#include <cstddef>
#include <memory>
#include <string>

#include "ui/ct_check_box.h"
#include "ui/ct_paint_backend_pixel.h"
#include "ui/ct_painter.h"
#include "ui/ct_style.h"
#include "ui/ct_style_basic.h"
#include "ui/ct_widget_base.h"
#include "event/ct_dispatcher.h"
#include "event/ct_event.h"
#include "event/ct_input.h"

#include "test_harness.h"
#include "alloc_tracking.h" // shared g_allocCount/g_counting (defined in
                            // test_ct_widget_base.cpp, the single anchor TU)

using crisp::event::CtEvent;
using crisp::event::CtEventOrigin;
using crisp::input::CtMouseAction;
using crisp::input::CtMouseButton;
using crisp::input::CtMouseButtons;
using crisp::input::CtMousePayload;
using crisp::input::CtToggledPayload;
using crisp::ui::CtButtonState;
using crisp::ui::CtExtendedControlStyle;
using crisp::ui::CtStyle;
using crisp::ui::CtBasicStyle;
using crisp::ui::CtCheckBox;
using crisp::ui::CtColor;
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

/// A press at (x, y) with the primary button.
CtMousePayload press(int x, int y) {
    CtMousePayload p;
    p.action = CtMouseAction::kPress;
    p.x = x;
    p.y = y;
    p.button = CtMouseButton::kPrimary;
    p.buttons.bits = CtMouseButtons::kPrimary;
    return p;
}

TEST_CASE(checkbox_initial_state_unchecked)
{
    auto root = CtWidgetBase::create();
    auto cb = CtCheckBox::create(root, u"Enable");
    EXPECT_FALSE(cb->isChecked());
    EXPECT_EQ(cb->text(), u"Enable");
    EXPECT_EQ(cb->width(), 0); // default geometry: owner places it
}

TEST_CASE(checkbox_click_toggles_and_emits)
{
    auto root = CtWidgetBase::create();
    root->setGeometry(CtRect{0, 0, 200, 200});
    auto cb = CtCheckBox::create(root, u"Enable");
    cb->setGeometry(CtRect{10, 10, 100, 30});

    int toggles = 0;
    bool lastChecked = false;
    auto token = cb->onToggled([&](CtEvent<CtToggledPayload>& ev) {
        ++toggles;
        lastChecked = ev.payload().checked;
        ev.accept();
    });

    // A press INSIDE the box (the first 16px of the widget) toggles.
    sendMouse(cb, press(12, 15));
    EXPECT_TRUE(cb->isChecked());
    EXPECT_EQ(toggles, 1);
    EXPECT_TRUE(lastChecked);

    // A second press toggles back.
    sendMouse(cb, press(12, 15));
    EXPECT_FALSE(cb->isChecked());
    EXPECT_EQ(toggles, 2);
    EXPECT_FALSE(lastChecked);
}

TEST_CASE(checkbox_press_on_text_area_is_not_a_toggle)
{
    auto root = CtWidgetBase::create();
    auto cb = CtCheckBox::create(root, u"Enable");
    cb->setGeometry(CtRect{0, 0, 100, 30});

    // Press beyond the box square (x >= 16): the label area - no toggle.
    sendMouse(cb, press(50, 15));
    EXPECT_FALSE(cb->isChecked());

    // Press OUTSIDE the widget entirely: ignored.
    sendMouse(cb, press(200, 200));
    EXPECT_FALSE(cb->isChecked());
}

TEST_CASE(checkbox_set_checked_emits_only_on_change)
{
    auto root = CtWidgetBase::create();
    auto cb = CtCheckBox::create(root, u"Enable");

    int toggles = 0;
    auto token = cb->onToggled([&](CtEvent<CtToggledPayload>& ev) {
        ++toggles;
        EXPECT_TRUE(ev.payload().checked);
        ev.accept();
    });

    cb->setChecked(true);
    EXPECT_TRUE(cb->isChecked());
    EXPECT_EQ(toggles, 1);

    // Same value: no-op (no event, no damage).
    cb->setChecked(true);
    EXPECT_EQ(toggles, 1);
}

TEST_CASE(checkbox_disabled_gate_rejects_input)
{
    auto root = CtWidgetBase::create();
    auto cb = CtCheckBox::create(root, u"Enable");
    cb->setGeometry(CtRect{0, 0, 100, 30});

    cb->setChecked(true);
    int toggles = 0;
    auto token = cb->onToggled([&](CtEvent<CtToggledPayload>&) {
        ++toggles;
    });

    // Disabled: dispatchInput gates the press - the machine never runs.
    cb->setEnabled(false);
    EXPECT_FALSE(cb->isEnabled());
    sendMouse(cb, press(12, 15));
    EXPECT_TRUE(cb->isChecked()); // unchanged (input rejected)
    EXPECT_EQ(toggles, 0);

    // The checked state is PRESERVED across disable (still shows the mark).
    EXPECT_TRUE(cb->isChecked());

    // Re-enable: the click works again.
    cb->setEnabled(true);
    sendMouse(cb, press(12, 15));
    EXPECT_FALSE(cb->isChecked());
    EXPECT_EQ(toggles, 1);
}

TEST_CASE(checkbox_toggled_payload_fields)
{
    auto root = CtWidgetBase::create();
    auto cb = CtCheckBox::create(root, u"X");
    cb->setGeometry(CtRect{0, 0, 60, 20});

    crisp::input::CtToggledPayload last;
    auto token = cb->onToggled([&](CtEvent<CtToggledPayload>& ev) {
        last = ev.payload(); // value semantics: copied
        ev.accept();
    });

    sendMouse(cb, press(12, 15));
    EXPECT_TRUE(last.checked);

    sendMouse(cb, press(12, 15));
    EXPECT_FALSE(last.checked);
}

TEST_CASE(checkbox_paints_box_mark_and_text)
{
    auto root = CtWidgetBase::create();
    auto cb = CtCheckBox::create(root, u"Hi"); // 2 chars x 8px = 16px
    cb->setGeometry(CtRect{0, 0, 80, 24});
    cb->setChecked(false);

    // Paint via a local painter session (the owner provides the painter).
    CtPaintBackendPixelBuffer backend(CtSize{100, 50});
    auto painter = std::make_unique<crisp::ui::CtPainter>();
    EXPECT_TRUE(painter->begin(backend));
    cb->paint(*painter, cb->geometry());
    painter->end();

    // The default style frame: 2*8 h-padding + 2*1 border = 18 wide,
    // 2*4 v-padding + 2*1 border = 10 high.
    // Box x = frame.width/2 = 9; box y = (24-16)/2 = 4.
    const CtColor boxFill = backend.pixel(10, 5);      // inside the box
    const CtColor boxBorder = backend.pixel(9, 4);     // box top-left corner
    EXPECT_EQ(boxFill, CtBasicStyle::kDefaultExtended.checkBoxBoxFill);
    EXPECT_EQ(boxBorder, CtBasicStyle::kDefaultExtended.checkBoxBoxBorder);

    // Unchecked: NO check-mark ink (the inner square stays the fill).
    const CtColor inner = backend.pixel(12, 8);
    EXPECT_EQ(inner, CtBasicStyle::kDefaultExtended.checkBoxBoxFill);

    // Checked: the inner square is the mark color.
    cb->setChecked(true);
    CtPaintBackendPixelBuffer backend2(CtSize{100, 50});
    auto painter2 = std::make_unique<crisp::ui::CtPainter>();
    EXPECT_TRUE(painter2->begin(backend2));
    cb->paint(*painter2, cb->geometry());
    painter2->end();
    const CtColor mark = backend2.pixel(12, 8);
    EXPECT_EQ(mark, CtBasicStyle::kDefaultExtended.checkMark);

    // The label text: starts at box.right() + gap = 25 + 6 = 31; the text
    // cell (16px wide, 16 high) is filled with the text color - assert a
    // glyph pixel inside the cell is NOT the background.
    const CtColor textPx = backend2.pixel(31, 8);
    EXPECT_EQ(textPx, CtBasicStyle::kDefaultPalette.textNormal);
}

TEST_CASE(checkbox_disabled_paints_label_in_disabled_color)
{
    // A disabled checkbox PRESERVES its checked state and paints the label
    // with the style's disabled text color (contract section 3.1: disabled
    // is a state drawn THROUGH the style, not a paint-time special case).
    auto root = CtWidgetBase::create();
    auto cb = CtCheckBox::create(root, u"Hi");
    cb->setGeometry(CtRect{0, 0, 80, 24});
    cb->setChecked(true);
    cb->setEnabled(false);

    CtPaintBackendPixelBuffer backend(CtSize{100, 50});
    auto painter = std::make_unique<crisp::ui::CtPainter>();
    EXPECT_TRUE(painter->begin(backend));
    cb->paint(*painter, cb->geometry());
    painter->end();

    // The check mark survives the disable (state is data, not ink).
    EXPECT_TRUE(cb->isChecked());
    EXPECT_EQ(backend.pixel(12, 8), CtBasicStyle::kDefaultExtended.checkMark);
    // The label uses the disabled palette entry (box.right() = 25, +6 gap).
    EXPECT_EQ(backend.pixel(31, 8), CtBasicStyle::kDefaultPalette.textDisabled);
}

TEST_CASE(checkbox_click_hot_path_allocates_zero)
{
    auto root = CtWidgetBase::create();
    auto cb = CtCheckBox::create(root, u"Hot");
    cb->setGeometry(CtRect{0, 0, 80, 24});

    // Warm-up: construction + one full toggle (the semantic dispatcher
    // is created lazily on first emit - warm it before arming).
    sendMouse(cb, press(12, 15));
    sendMouse(cb, press(12, 15));
    cb->clearDamage();

    // Armed hot path: a click toggle performs ZERO heap allocations.
    g_allocCount.store(0, std::memory_order_relaxed);
    g_counting.store(true, std::memory_order_relaxed);
    for (int i = 0; i < 50; ++i)
        sendMouse(cb, press(12, 15));
    g_counting.store(false, std::memory_order_relaxed);
    const std::size_t allocs = g_allocCount.load(std::memory_order_relaxed);

    EXPECT_EQ(allocs, 0u);
}

TEST_CASE(checkbox_hit_area_matches_the_painted_box)
{
    // Section 3.1: the clickable area IS the painted box. Regression: the
    // old hit-test started at x = 0 with a hard-coded 16px width, so the
    // left padding toggled and the box's right edge did not.
    auto root = CtWidgetBase::create();
    auto cb = CtCheckBox::create(root, u"Hi");
    cb->setGeometry(CtRect{0, 0, 80, 24});

    // The default style puts the box at x = 9 (frame.width / 2 = 18/2),
    // 16px wide: x in [9, 25), y in [4, 20).
    // 1. padding left of the box: NOT a toggle.
    sendMouse(cb, press(4, 12));
    EXPECT_FALSE(cb->isChecked());
    // 2. the box's right half: toggles (the old code stopped at 16).
    sendMouse(cb, press(22, 12));
    EXPECT_TRUE(cb->isChecked());
    // 3. vertically outside the box but inside the widget: NOT a toggle.
    sendMouse(cb, press(12, 1));
    EXPECT_TRUE(cb->isChecked());
    // 4. the text area right of the box: NOT a toggle.
    sendMouse(cb, press(40, 12));
    EXPECT_TRUE(cb->isChecked());
}

TEST_CASE(checkbox_hit_area_follows_a_style_chosen_box_size)
{
    // The style's checkBoxBoxSizePx must move the box AND its hit area
    // together (U6-D6 "the style sizes are consumed").
    class CtTinyBoxStyle final : public CtStyle {
    public:
        CtColor textColor(const CtWidgetBase& w) const noexcept override {
            return m_base.textColor(w);
        }
        CtColor backgroundColor(const CtWidgetBase& w) const noexcept override {
            return m_base.backgroundColor(w);
        }
        CtColor borderColor(const CtWidgetBase& w) const noexcept override {
            return m_base.borderColor(w);
        }
        int borderWidth(const CtWidgetBase& w) const noexcept override {
            return m_base.borderWidth(w);
        }
        CtColor textColorForState(const CtWidgetBase& w,
                                  CtButtonState s) const noexcept override {
            return m_base.textColorForState(w, s);
        }
        CtSize sizeHint(const CtWidgetBase& w) const noexcept override {
            return m_base.sizeHint(w);
        }
        CtExtendedControlStyle extendedControlStyle(
            const CtWidgetBase& w) const noexcept override {
            CtExtendedControlStyle ext = m_base.extendedControlStyle(w);
            ext.checkBoxBoxSizePx = 8; // half the default
            return ext;
        }

    private:
        CtBasicStyle m_base;
    };

    auto root = CtWidgetBase::create();
    auto cb = CtCheckBox::create(root, u"Hi");
    cb->setGeometry(CtRect{0, 0, 80, 24});
    CtTinyBoxStyle tiny;
    cb->setStyle(&tiny);

    // Box: x in [9, 17), y centered: (24-8)/2 = 8 -> [8, 16).
    // A press at x = 20 is OUTSIDE the smaller box (it would be inside the
    // default 16px box) -> no toggle.
    sendMouse(cb, press(20, 12));
    EXPECT_FALSE(cb->isChecked());
    // The centre of the smaller box toggles.
    sendMouse(cb, press(12, 12));
    EXPECT_TRUE(cb->isChecked());
}

} // namespace (anonymous)
