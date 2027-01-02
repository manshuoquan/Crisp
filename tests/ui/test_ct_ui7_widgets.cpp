// test_ct_ui7_widgets.cpp - UI7 basic-widget unit tests.
// Covers tri-state check box, checkable push/tool buttons and exclusive
// radio group contracts from docs/ui/18 rev.2. Hand-written test doubles,
// no mock framework (project rule).

#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "alloc_tracking.h"
#include "test_harness.h"

#include "event/ct_check_state_payload.h"
#include "event/ct_click_payload.h"
#include "event/ct_event.h"
#include "event/ct_toggled_payload.h"
#include "ui/ct_button_group.h"
#include "ui/ct_check_box.h"
#include "ui/ct_paint_backend_pixel.h"
#include "ui/ct_painter.h"
#include "ui/ct_push_button.h"
#include "ui/ct_radio_button.h"
#include "ui/ct_style.h"
#include "ui/ct_style_basic.h"
#include "ui/ct_tool_button.h"
#include "ui/ct_widget_base.h"

using crisp::event::CtEvent;
using crisp::event::CtEventOrigin;
using crisp::input::CtCheckState;
using crisp::input::CtCheckStatePayload;
using crisp::input::CtClickPayload;
using crisp::input::CtMouseAction;
using crisp::input::CtMouseButton;
using crisp::input::CtMouseButtons;
using crisp::input::CtMousePayload;
using crisp::input::CtToggledPayload;
using crisp::ui::CtBasicStyle;
using crisp::ui::CtButtonGroup;
using crisp::ui::CtButtonState;
using crisp::ui::CtCheckBox;
using crisp::ui::CtColor;
using crisp::ui::CtExtendedControlStyle;
using crisp::ui::CtPaintBackendPixelBuffer;
using crisp::ui::CtPainter;
using crisp::ui::CtPushButton;
using crisp::ui::CtRadioButton;
using crisp::ui::CtRect;
using crisp::ui::CtSize;
using crisp::ui::CtStyle;
using crisp::ui::CtToolButton;
using crisp::ui::CtWidgetBase;

namespace {

void sendMouse(const std::shared_ptr<CtWidgetBase>& widget,
               const CtMousePayload& payload) {
    CtEvent<CtMousePayload> ev(CtEventOrigin::kSystem, payload);
    widget->dispatchInput(ev);
}

CtMousePayload clickAt(int x, int y, CtMouseAction action) {
    CtMousePayload p;
    p.action = action;
    p.x = x;
    p.y = y;
    p.button = CtMouseButton::kPrimary;
    p.buttons.bits = action == CtMouseAction::kPress
                         ? CtMouseButtons::kPrimary
                         : 0;
    return p;
}

TEST_CASE(ui7_checkbox_tristate_cycle_and_event_order)
{
    auto root = CtWidgetBase::create();
    auto cb = CtCheckBox::create(root, u"Tri");
    cb->setGeometry(CtRect{0, 0, 100, 30});
    cb->setTristate(true);

    std::vector<std::string> events;
    [[maybe_unused]] const auto stateToken = cb->onCheckStateChanged(
        [&](CtEvent<CtCheckStatePayload>& ev) {
            events.push_back("S" +
                             std::to_string(static_cast<int>(ev.payload().state)));
            ev.accept();
        });
    [[maybe_unused]] const auto toggleToken = cb->onToggled(
        [&](CtEvent<CtToggledPayload>& ev) {
            events.push_back(ev.payload().checked ? "T1" : "T0");
            ev.accept();
        });

    const CtMousePayload p = clickAt(12, 15, CtMouseAction::kPress);
    sendMouse(cb, p);
    EXPECT_EQ(cb->checkState(), CtCheckState::kPartiallyChecked);
    sendMouse(cb, p);
    EXPECT_EQ(cb->checkState(), CtCheckState::kChecked);
    sendMouse(cb, p);
    EXPECT_EQ(cb->checkState(), CtCheckState::kUnchecked);

    // One ordered stream proves check-state is emitted BEFORE toggled.
    EXPECT_EQ(events.size(), 5u);
    EXPECT_EQ(events[0], "S1");
    EXPECT_EQ(events[1], "S2");
    EXPECT_EQ(events[2], "T1");
    EXPECT_EQ(events[3], "S0");
    EXPECT_EQ(events[4], "T0");
}

TEST_CASE(ui7_checkbox_set_tristate_false_collapses_partial)
{
    auto root = CtWidgetBase::create();
    auto cb = CtCheckBox::create(root, u"Tri");
    cb->setTristate(true);
    cb->setCheckState(CtCheckState::kPartiallyChecked);

    int stateEvents = 0;
    int toggleEvents = 0;
    auto s = cb->onCheckStateChanged([&](CtEvent<CtCheckStatePayload>& ev) {
        ++stateEvents;
        ev.accept();
    });
    auto t = cb->onToggled([&](CtEvent<CtToggledPayload>& ev) {
        ++toggleEvents;
        ev.accept();
    });

    cb->setTristate(false);
    EXPECT_EQ(cb->checkState(), CtCheckState::kUnchecked);
    EXPECT_EQ(stateEvents, 1);
    EXPECT_EQ(toggleEvents, 0);
}

TEST_CASE(ui7_checkbox_set_tristate_false_collapses_injected_partial)
{
    auto root = CtWidgetBase::create();
    auto cb = CtCheckBox::create(root, u"Tri");
    // A programmatic setter can put a two-state check box into partial;
    // setTristate(false) must still collapse it (UI7 D2).
    cb->setCheckState(CtCheckState::kPartiallyChecked);
    cb->setTristate(false);
    EXPECT_EQ(cb->checkState(), CtCheckState::kUnchecked);
}

TEST_CASE(ui7_push_button_checkable_click_and_programmatic_toggle)
{
    auto root = CtWidgetBase::create();
    auto button = CtPushButton::create(root, u"Toggle");
    button->setGeometry(CtRect{0, 0, 100, 30});
    button->setCheckable(true);

    std::vector<std::string> events;
    [[maybe_unused]] const auto c = button->onClick(
        [&](CtEvent<CtClickPayload>& ev) {
            events.push_back("C");
            ev.accept();
        });
    [[maybe_unused]] const auto t = button->onToggled(
        [&](CtEvent<CtToggledPayload>& ev) {
            events.push_back(ev.payload().checked ? "T1" : "T0");
            ev.accept();
        });

    sendMouse(button, clickAt(10, 10, CtMouseAction::kPress));
    sendMouse(button, clickAt(10, 10, CtMouseAction::kRelease));
    EXPECT_EQ(events.size(), 2u);
    EXPECT_EQ(events[0], "C"); // click is emitted before toggled
    EXPECT_EQ(events[1], "T1");
    EXPECT_TRUE(button->isChecked());

    button->setChecked(false);
    EXPECT_EQ(events.size(), 3u);
    EXPECT_EQ(events[2], "T0");
    EXPECT_FALSE(button->isChecked());

    button->setCheckable(false);
    button->setChecked(true);
    EXPECT_FALSE(button->isChecked());
    EXPECT_EQ(events.size(), 3u);
}

TEST_CASE(ui7_tool_button_inherits_checkable_click)
{
    auto root = CtWidgetBase::create();
    auto tool = CtToolButton::create(root, u"Tool");
    tool->setGeometry(CtRect{0, 0, 100, 30});
    tool->setCheckable(true);

    std::vector<std::string> events;
    [[maybe_unused]] const auto c = tool->onClick(
        [&](CtEvent<CtClickPayload>& ev) {
            events.push_back("C");
            ev.accept();
        });
    [[maybe_unused]] const auto t = tool->onToggled(
        [&](CtEvent<CtToggledPayload>& ev) {
            events.push_back(ev.payload().checked ? "T1" : "T0");
            ev.accept();
        });

    sendMouse(tool, clickAt(10, 10, CtMouseAction::kPress));
    sendMouse(tool, clickAt(10, 10, CtMouseAction::kRelease));
    EXPECT_EQ(events.size(), 2u);
    EXPECT_EQ(events[0], "C"); // tool button inherits click-before-toggled
    EXPECT_EQ(events[1], "T1");
    EXPECT_TRUE(tool->isChecked());
}

TEST_CASE(ui7_radio_group_exclusive_event_order)
{
    auto root = CtWidgetBase::create();
    auto group = CtButtonGroup::create();
    auto r1 = CtRadioButton::create(root, u"One", group);
    auto r2 = CtRadioButton::create(root, u"Two", group);
    r1->setGeometry(CtRect{0, 0, 100, 30});
    r2->setGeometry(CtRect{100, 0, 100, 30});

    std::vector<int> order;
    auto t1 = r1->onToggled([&](CtEvent<CtToggledPayload>& ev) {
        order.push_back(ev.payload().checked ? 10 : 11);
        ev.accept();
    });
    auto t2 = r2->onToggled([&](CtEvent<CtToggledPayload>& ev) {
        order.push_back(ev.payload().checked ? 20 : 21);
        ev.accept();
    });

    sendMouse(r1, clickAt(12, 15, CtMouseAction::kPress));
    sendMouse(r2, clickAt(12, 15, CtMouseAction::kPress));
    EXPECT_FALSE(r1->isChecked());
    EXPECT_TRUE(r2->isChecked());
    EXPECT_EQ(order.size(), 3u);
    EXPECT_EQ(order[0], 10);
    EXPECT_EQ(order[1], 20);
    EXPECT_EQ(order[2], 11);

    sendMouse(r2, clickAt(12, 15, CtMouseAction::kPress));
    EXPECT_EQ(order.size(), 3u); // checked radio click is a no-op
}

TEST_CASE(ui7_radio_group_remove_stops_exclusivity)
{
    auto root = CtWidgetBase::create();
    auto group = CtButtonGroup::create();
    auto r1 = CtRadioButton::create(root, u"One", group);
    auto r2 = CtRadioButton::create(root, u"Two", group);
    r1->setChecked(true);
    group->remove(r2);
    EXPECT_TRUE(r2->group().expired());

    r2->setChecked(true);
    EXPECT_TRUE(r1->isChecked());
    EXPECT_TRUE(r2->isChecked());
}

TEST_CASE(ui7_radio_press_hot_path_allocates_zero)
{
    auto root = CtWidgetBase::create();
    auto group = CtButtonGroup::create();
    auto radio = CtRadioButton::create(root, u"One", group);
    radio->setGeometry(CtRect{0, 0, 100, 30});
    int toggles = 0;
    auto t = radio->onToggled([&](CtEvent<CtToggledPayload>& ev) {
        ++toggles;
        ev.accept();
    });

    const CtMousePayload p = clickAt(12, 15, CtMouseAction::kPress);
    g_allocCount = 0;
    g_counting = true;
    sendMouse(radio, p);
    g_counting = false;
    EXPECT_EQ(g_allocCount.load(), static_cast<std::size_t>(0));
    EXPECT_EQ(toggles, 1);
}

TEST_CASE(ui7_checkbox_programmatic_state_table)
{
    auto root = CtWidgetBase::create();
    auto cb = CtCheckBox::create(root, u"Tri");
    cb->setTristate(true);

    std::vector<std::string> events;
    [[maybe_unused]] const auto s = cb->onCheckStateChanged(
        [&](CtEvent<CtCheckStatePayload>& ev) {
            events.push_back("S" +
                             std::to_string(static_cast<int>(ev.payload().state)));
            ev.accept();
        });
    [[maybe_unused]] const auto t = cb->onToggled(
        [&](CtEvent<CtToggledPayload>& ev) {
            events.push_back(ev.payload().checked ? "T1" : "T0");
            ev.accept();
        });

    cb->setCheckState(CtCheckState::kPartiallyChecked);
    cb->setChecked(false); // partial -> unchecked: no toggled
    cb->setCheckState(CtCheckState::kChecked);
    cb->setCheckState(CtCheckState::kPartiallyChecked);
    cb->setCheckState(CtCheckState::kUnchecked);
    cb->setCheckState(CtCheckState::kChecked);
    cb->setCheckState(CtCheckState::kChecked); // same state: no event

    EXPECT_EQ(events.size(), 9u);
    EXPECT_EQ(events[0], "S1");
    EXPECT_EQ(events[1], "S0");
    EXPECT_EQ(events[2], "S2");
    EXPECT_EQ(events[3], "T1");
    EXPECT_EQ(events[4], "S1");
    EXPECT_EQ(events[5], "T0");
    EXPECT_EQ(events[6], "S0");
    EXPECT_EQ(events[7], "S2");
    EXPECT_EQ(events[8], "T1");
}

TEST_CASE(ui7_checkbox_partial_paint_uses_smaller_mark)
{
    auto root = CtWidgetBase::create();
    auto cb = CtCheckBox::create(root, u"Hi");
    cb->setGeometry(CtRect{0, 0, 80, 24});
    cb->setTristate(true);
    cb->setCheckState(CtCheckState::kPartiallyChecked);

    CtPaintBackendPixelBuffer backend(CtSize{100, 50});
    auto painter = std::make_unique<crisp::ui::CtPainter>();
    EXPECT_TRUE(painter->begin(backend));
    cb->paint(*painter, cb->geometry());
    painter->end();

    // Partial mark inset is boxEdge/3; checked inset is boxEdge/5.
    const CtColor partialEdge = backend.pixel(12, 8);
    const CtColor partialCenter = backend.pixel(18, 14);
    EXPECT_EQ(partialEdge, CtBasicStyle::kDefaultExtended.checkBoxBoxFill);
    EXPECT_EQ(partialCenter, CtBasicStyle::kDefaultExtended.checkMark);

    cb->setCheckState(CtCheckState::kChecked);
    auto checkedPainter = std::make_unique<crisp::ui::CtPainter>();
    EXPECT_TRUE(checkedPainter->begin(backend));
    cb->paint(*checkedPainter, cb->geometry());
    checkedPainter->end();
    EXPECT_EQ(backend.pixel(12, 8), CtBasicStyle::kDefaultExtended.checkMark);
}

TEST_CASE(ui7_widgets_disabled_gate_preserves_checked_state)
{
    auto root = CtWidgetBase::create();

    auto cb = CtCheckBox::create(root, u"Tri");
    cb->setGeometry(CtRect{0, 0, 100, 24});
    cb->setTristate(true);
    EXPECT_EQ(cb->checkState(), CtCheckState::kUnchecked);
    cb->setCheckState(CtCheckState::kPartiallyChecked);
    cb->setEnabled(false);
    sendMouse(cb, clickAt(12, 12, CtMouseAction::kPress));
    EXPECT_EQ(cb->checkState(), CtCheckState::kPartiallyChecked);

    auto radio = CtRadioButton::create(root, u"R");
    radio->setGeometry(CtRect{0, 30, 100, 30});
    EXPECT_FALSE(radio->isChecked());
    radio->setChecked(true);
    radio->setEnabled(false);
    sendMouse(radio, clickAt(12, 15, CtMouseAction::kPress));
    EXPECT_TRUE(radio->isChecked());

    auto button = CtPushButton::create(root, u"B");
    button->setGeometry(CtRect{0, 70, 100, 30});
    EXPECT_FALSE(button->isChecked());
    button->setCheckable(true);
    button->setChecked(true);
    button->setEnabled(false);
    sendMouse(button, clickAt(10, 10, CtMouseAction::kPress));
    sendMouse(button, clickAt(10, 10, CtMouseAction::kRelease));
    EXPECT_TRUE(button->isChecked());

    auto tool = CtToolButton::create(root, u"T");
    tool->setGeometry(CtRect{0, 110, 100, 30});
    EXPECT_FALSE(tool->isChecked());
    tool->setCheckable(true);
    tool->setChecked(true);
    tool->setEnabled(false);
    sendMouse(tool, clickAt(10, 10, CtMouseAction::kPress));
    sendMouse(tool, clickAt(10, 10, CtMouseAction::kRelease));
    EXPECT_TRUE(tool->isChecked());
}

TEST_CASE(ui7_radio_hit_area_follows_style_size)
{
    class CtSmallRadioStyle final : public CtStyle {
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
            ext.checkBoxBoxSizePx = 8;
            return ext;
        }

    private:
        CtBasicStyle m_base;
    };

    auto root = CtWidgetBase::create();
    auto radio = CtRadioButton::create(root, u"Hi");
    radio->setGeometry(CtRect{0, 0, 80, 24});
    CtSmallRadioStyle smallStyle;
    radio->setStyle(&smallStyle);

    sendMouse(radio, clickAt(20, 12, CtMouseAction::kPress));
    EXPECT_FALSE(radio->isChecked());
    sendMouse(radio, clickAt(12, 12, CtMouseAction::kPress));
    EXPECT_TRUE(radio->isChecked());
}

TEST_CASE(ui7_two_groups_are_independent)
{
    auto root = CtWidgetBase::create();
    auto groupA = CtButtonGroup::create();
    auto groupB = CtButtonGroup::create();
    auto a1 = CtRadioButton::create(root, u"A1", groupA);
    auto a2 = CtRadioButton::create(root, u"A2", groupA);
    auto b1 = CtRadioButton::create(root, u"B1", groupB);

    a1->setChecked(true);
    b1->setChecked(true);
    a2->setChecked(true);

    EXPECT_FALSE(a1->isChecked());
    EXPECT_TRUE(a2->isChecked());
    EXPECT_TRUE(b1->isChecked());
}

TEST_CASE(ui7_group_expired_radio_is_pruned_safely)
{
    auto group = CtButtonGroup::create();
    {
        auto root = CtWidgetBase::create();
        auto radio = CtRadioButton::create(root, u"Temp", group);
        radio->setChecked(true);
    }

    auto root = CtWidgetBase::create();
    auto live = CtRadioButton::create(root, u"Live", group);
    live->setChecked(true);
    group->notifyChecked(nullptr); // skips/prunes the expired entry
    EXPECT_FALSE(live->isChecked());
}

TEST_CASE(ui7_group_cross_thread_mutators_degrade)
{
#ifndef NDEBUG
    EXPECT_TRUE(true); // Debug builds abort by the thread-affinity contract.
#else
    auto root = CtWidgetBase::create();
    auto group = CtButtonGroup::create();
    auto r1 = CtRadioButton::create(root, u"R1", group);
    auto r2 = CtRadioButton::create(root, u"R2", group);
    auto outsider = CtRadioButton::create(root, u"Out");
    r1->setChecked(true);

    std::thread worker([&] {
        group->remove(r1);             // ignored: wrong thread
        group->add(outsider);          // ignored: wrong thread
        r2->setChecked(true);          // ignored: radio affinity
        outsider->setChecked(true);    // ignored: radio affinity
    });
    worker.join();

    EXPECT_TRUE(r1->isChecked());
    EXPECT_FALSE(r2->isChecked());
    EXPECT_FALSE(outsider->isChecked());
#endif
}

TEST_CASE(ui7_group_notify_survives_handler_mutation)
{
    auto root = CtWidgetBase::create();
    auto group = CtButtonGroup::create();
    auto r1 = CtRadioButton::create(root, u"R1", group);
    auto r2 = CtRadioButton::create(root, u"R2", group);
    auto r3 = CtRadioButton::create(root, u"R3", group);
    std::shared_ptr<CtRadioButton> outsider;
    bool handlerRan = false;

    [[maybe_unused]] const auto token = r1->onToggled(
        [&](CtEvent<CtToggledPayload>& ev) {
            if (ev.payload().checked) {
                ev.accept();
                return;
            }
            handlerRan = true;
            group->remove(r3);
            outsider = CtRadioButton::create(root, u"Out", group);
            outsider->setChecked(true);
            ev.accept();
        });

    r1->setChecked(true);
    r2->setChecked(true);

    EXPECT_TRUE(handlerRan);
    EXPECT_TRUE(outsider != nullptr);
    EXPECT_FALSE(r1->isChecked());
    // The outer notification is still for r2, so the newly added radio is
    // cleared when the loop reaches it. The important contract is that
    // add/remove inside a toggled handler does not invalidate iteration.
    EXPECT_FALSE(outsider->isChecked());
}

TEST_CASE(ui7_group_rejects_cross_thread_affinity)
{
    auto root = CtWidgetBase::create();
    std::shared_ptr<CtButtonGroup> foreign;
    std::thread worker([&] { foreign = CtButtonGroup::create(); });
    worker.join();

    auto radio = CtRadioButton::create(root, u"R", foreign);
    EXPECT_TRUE(radio->group().expired());
}

TEST_CASE(ui7_checkable_buttons_paint_checked_inner_frame)
{
    auto root = CtWidgetBase::create();
    auto button = CtPushButton::create(root, u"B");
    button->setGeometry(CtRect{0, 0, 80, 24});
    button->setCheckable(true);

    // One painter is REUSED: CtPainter owns a large command buffer, so five
    // simultaneous stack instances would overflow the test thread stack.
    auto painter = std::make_unique<crisp::ui::CtPainter>();
    CtPaintBackendPixelBuffer backend(CtSize{100, 50});
    EXPECT_TRUE(painter->begin(backend));
    button->paint(*painter, button->geometry());
    painter->end();
    EXPECT_EQ(backend.pixel(5, 2), CtBasicStyle::kDefaultPalette.background);

    button->setChecked(true);
    EXPECT_TRUE(painter->begin(backend));
    button->paint(*painter, button->geometry());
    painter->end();
    EXPECT_EQ(backend.pixel(5, 2), CtBasicStyle::kDefaultPalette.border);

    auto tool = CtToolButton::create(root, u"T");
    tool->setGeometry(CtRect{0, 30, 80, 24});
    tool->setCheckable(true);
    tool->setChecked(true);
    CtPaintBackendPixelBuffer toolBackend(CtSize{100, 70});
    EXPECT_TRUE(painter->begin(toolBackend));
    tool->paint(*painter, tool->geometry());
    painter->end();
    EXPECT_EQ(toolBackend.pixel(5, 32), CtBasicStyle::kDefaultPalette.border);

    CtBasicStyle::Palette altPalette = CtBasicStyle::kDefaultPalette;
    altPalette.background = CtColor{10, 20, 30, 255};
    altPalette.border = CtColor{40, 50, 60, 255};
    CtBasicStyle altStyle(altPalette);
    button->setStyle(&altStyle);
    tool->setStyle(&altStyle);

    CtPaintBackendPixelBuffer styled(CtSize{100, 50});
    EXPECT_TRUE(painter->begin(styled));
    button->paint(*painter, button->geometry());
    painter->end();
    EXPECT_EQ(styled.pixel(5, 2), altPalette.border);
    EXPECT_EQ(styled.pixel(5, 10), altPalette.background);

    CtPaintBackendPixelBuffer styledTool(CtSize{100, 70});
    EXPECT_TRUE(painter->begin(styledTool));
    tool->paint(*painter, tool->geometry());
    painter->end();
    EXPECT_EQ(styledTool.pixel(5, 32), altPalette.border);

    sendMouse(button, clickAt(10, 10, CtMouseAction::kPress));
    sendMouse(button, clickAt(10, 10, CtMouseAction::kRelease));
    EXPECT_FALSE(button->isChecked()); // hit area follows the same widget rect
}

TEST_CASE(ui7_checkable_buttons_hot_path_allocates_zero)
{
    auto root = CtWidgetBase::create();
    auto button = CtPushButton::create(root, u"B");
    button->setGeometry(CtRect{0, 0, 80, 24});
    button->setCheckable(true);
    auto tool = CtToolButton::create(root, u"T");
    tool->setGeometry(CtRect{0, 30, 80, 24});
    tool->setCheckable(true);

    [[maybe_unused]] const auto bc = button->onClick(
        [](CtEvent<CtClickPayload>& ev) { ev.accept(); });
    [[maybe_unused]] const auto bt = button->onToggled(
        [](CtEvent<CtToggledPayload>& ev) { ev.accept(); });
    [[maybe_unused]] const auto tc = tool->onClick(
        [](CtEvent<CtClickPayload>& ev) { ev.accept(); });
    [[maybe_unused]] const auto tt = tool->onToggled(
        [](CtEvent<CtToggledPayload>& ev) { ev.accept(); });

    const CtMousePayload press = clickAt(10, 10, CtMouseAction::kPress);
    const CtMousePayload release = clickAt(10, 10, CtMouseAction::kRelease);
    sendMouse(button, press);
    sendMouse(button, release);
    sendMouse(tool, press);
    sendMouse(tool, release); // warm up both lazy dispatchers

    g_allocCount = 0;
    g_counting = true;
    for (int i = 0; i < 50; ++i) {
        sendMouse(button, press);
        sendMouse(button, release);
        sendMouse(tool, press);
        sendMouse(tool, release);
    }
    g_counting = false;
    EXPECT_EQ(g_allocCount.load(), static_cast<std::size_t>(0));
}

} // namespace
