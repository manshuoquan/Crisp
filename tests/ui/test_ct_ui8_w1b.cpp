// Unit tests: UI8 W1-b atomic controls (CtFrame, CtGroupBox,
// CtAbstractSlider, CtSlider, CtProgressBar) and append-only semantic
// payloads (docs/ui/20 rev.3 sec. 3/4/4.1).
//
// Hand-written test doubles only (no mock framework, project rule).

#include <climits>
#include <cstddef>
#include <memory>
#include <string>
#include <variant>
#include <vector>

#include "event/ct_dispatcher.h"
#include "event/ct_event.h"
#include "event/ct_input.h"
#include "event/ct_thread_affinity.h"
#include "ui/ct_abstract_slider.h"
#include "ui/ct_dispatcher_registry.h"
#include "ui/ct_frame.h"
#include "ui/ct_group_box.h"
#include "ui/ct_paint_backend.h"
#include "ui/ct_paint_backend_pixel.h"
#include "ui/ct_paint_cmd.h"
#include "ui/ct_painter.h"
#include "ui/ct_progress_bar.h"
#include "ui/ct_slider.h"
#include "ui/ct_widget_base.h"

#include "alloc_tracking.h"
#include "test_harness.h"

using crisp::event::CtEvent;
using crisp::event::CtEventOrigin;
using crisp::event::CtHandlerToken;
using crisp::input::CtDoubleValueChangedPayload;
using crisp::input::CtKeyAction;
using crisp::input::CtKeyButton;
using crisp::input::CtKeyPayload;
using crisp::input::CtKeySequenceChangedPayload;
using crisp::input::CtMouseAction;
using crisp::input::CtMousePayload;
using crisp::input::CtSliderMovedPayload;
using crisp::input::CtToggledPayload;
using crisp::input::CtDateTimeChangedPayload;
using crisp::input::CtValueChangedPayload;
using crisp::ui::CtAbstractSlider;
using crisp::ui::CtColor;
using crisp::ui::CtFrame;
using crisp::ui::CtGroupBox;
using crisp::ui::CtPaintBackend;
using crisp::ui::CtPaintBackendPixelBuffer;
using crisp::ui::CtPaintCmd;
using crisp::ui::CtPaintMetrics;
using crisp::ui::CtPainter;
using crisp::ui::CtPoint;
using crisp::ui::CtProgressBar;
using crisp::ui::CtRect;
using crisp::ui::CtRegion;
using crisp::ui::CtSemanticEventSet;
using crisp::ui::CtSize;
using crisp::ui::CtSlider;
using crisp::ui::CtWidgetBase;
using crisp::ui::kGroupBoxIndicatorRect;
using crisp::ui::kMaxFrameLineWidth;

namespace {

/// Record painted commands and damage for command-type assertions.
class CtCmdRecorder final : public CtPaintBackend {
public:
    explicit CtCmdRecorder(const CtSize& size) : m_size(size) {}
    CtSize size() const noexcept override {
        return m_affinity.assertSameThread() ? m_size : CtSize{};
    }
    void submitCommands(const CtPaintCmd* cmds,
                        std::size_t count) noexcept override {
        m_cmds.clear();
        m_cmds.assign(cmds, cmds + count);
    }
    void flush(const CtRegion& damage) noexcept override {
        m_damage = damage;
    }
    bool present(const CtRect&) noexcept override { return true; }
    bool fontMetrics(const crisp::ui::CtFont&, const std::u16string_view&,
                     CtPaintMetrics&) const noexcept override {
        return false;
    }
    const std::vector<CtPaintCmd>& commands() const noexcept {
        return m_cmds;
    }
    CtRegion damage() const noexcept { return m_damage; }

private:
    CtSize m_size;
    std::vector<CtPaintCmd> m_cmds;
    CtRegion m_damage;
    crisp::event::CtThreadAffinity m_affinity;
};

/// Paint `w` into a recorder using its widget-local rect.
void paintWidget(const std::shared_ptr<CtWidgetBase>& w, CtPainter& painter,
                 const CtRect& rect) {
    if (auto frame = std::dynamic_pointer_cast<CtFrame>(w))
        frame->paint(painter, rect);
    else if (auto group = std::dynamic_pointer_cast<CtGroupBox>(w))
        group->paint(painter, rect);
    else if (auto slider = std::dynamic_pointer_cast<CtSlider>(w))
        slider->paint(painter, rect);
    else if (auto bar = std::dynamic_pointer_cast<CtProgressBar>(w))
        bar->paint(painter, rect);
}

void sendMouse(const std::shared_ptr<CtWidgetBase>& w,
               CtMouseAction action, int x, int y) {
    CtMousePayload p;
    p.action = action;
    p.x = x;
    p.y = y;
    CtEvent<CtMousePayload> ev(CtEventOrigin::kSystem, p);
    w->dispatchInput(ev);
}

void click(const std::shared_ptr<CtWidgetBase>& w, int x, int y) {
    sendMouse(w, CtMouseAction::kPress, x, y);
    sendMouse(w, CtMouseAction::kRelease, x, y);
}

void sendKey(const std::shared_ptr<CtWidgetBase>& w, CtKeyButton key) {
    CtKeyPayload p;
    p.action = CtKeyAction::kPress;
    p.key = key;
    CtEvent<CtKeyPayload> ev(CtEventOrigin::kSystem, p);
    w->dispatchInput(ev);
}

} // namespace

TEST_CASE(semantic_event_set_append_only_slots)
{
    EXPECT_EQ(std::variant_size_v<CtSemanticEventSet::any_type>, 12u);
    EXPECT_TRUE((CtSemanticEventSet::contains<CtValueChangedPayload>));
    EXPECT_TRUE((CtSemanticEventSet::contains<CtDoubleValueChangedPayload>));
    EXPECT_TRUE((CtSemanticEventSet::contains<CtSliderMovedPayload>));
    EXPECT_TRUE((CtSemanticEventSet::contains<CtDateTimeChangedPayload>));
    EXPECT_TRUE((CtSemanticEventSet::contains<CtKeySequenceChangedPayload>));
    CtValueChangedPayload v;
    v.value = 42;
    EXPECT_EQ(v.value, 42);
    CtDateTimeChangedPayload dt;
    dt.parts.year = 2024;
    EXPECT_EQ(dt.parts.year, 2024);
}

TEST_CASE(frame_shape_and_paint_commands)
{
    auto root = CtWidgetBase::create();
    auto frame = CtFrame::create(root, CtFrame::Shape::kBox, 2);
    frame->setGeometry(CtRect{0, 0, 40, 20});
    EXPECT_EQ(frame->shape(), CtFrame::Shape::kBox);
    EXPECT_EQ(frame->lineWidth(), 2);
    frame->setLineWidth(0);
    EXPECT_EQ(frame->lineWidth(), 1);
    frame->setLineWidth(1000);
    EXPECT_EQ(frame->lineWidth(), kMaxFrameLineWidth);

    CtCmdRecorder rec(CtSize{40, 20});
    auto painter = std::make_unique<CtPainter>();
    EXPECT_TRUE(painter->begin(rec));
    paintWidget(frame, *painter, CtRect{0, 0, 40, 20});
    painter->end();
    EXPECT_EQ(rec.commands().size(), 5u); // 1 background + 4 border fills
    for (const CtPaintCmd& cmd : rec.commands())
        EXPECT_EQ(static_cast<int>(cmd.type), 0); // kFillRect

    frame->setShape(CtFrame::Shape::kHLine);
    frame->setLineWidth(1);
    auto painter2 = std::make_unique<CtPainter>();
    EXPECT_TRUE(painter2->begin(rec));
    paintWidget(frame, *painter2, CtRect{0, 0, 40, 20});
    painter2->end();
    EXPECT_EQ(rec.commands().size(), 1u);
    EXPECT_EQ(static_cast<int>(rec.commands()[0].type), 2); // kDrawLine
}

TEST_CASE(group_box_indicator_toggle_and_paint)
{
    constexpr CtRect expected{4, 4, 16, 16};
    EXPECT_EQ(kGroupBoxIndicatorRect.x, expected.x);
    EXPECT_EQ(kGroupBoxIndicatorRect.width, expected.width);

    auto root = CtWidgetBase::create();
    auto group = CtGroupBox::create(root, u"Title", true);
    group->setGeometry(CtRect{10, 10, 80, 30});
    std::vector<int> toggles;
    CtHandlerToken token = group->onToggled(
        [&](CtEvent<CtToggledPayload>& ev) {
            toggles.push_back(ev.payload().checked ? 2 : 0);
            ev.accept();
        });

    click(group, 10, 10); // widget-local (10,10) hits the indicator
    EXPECT_EQ(toggles.size(), 1u);
    EXPECT_EQ(toggles[0], 2);
    EXPECT_TRUE(group->isChecked());
    click(group, 2, 2); // outside indicator: no toggle
    EXPECT_EQ(toggles.size(), 1u);
    click(group, 10, 10);
    EXPECT_EQ(toggles.size(), 2u);
    EXPECT_EQ(toggles[1], 0);

    CtCmdRecorder rec(CtSize{80, 30});
    auto painter = std::make_unique<CtPainter>();
    EXPECT_TRUE(painter->begin(rec));
    paintWidget(group, *painter, CtRect{0, 0, 80, 30});
    painter->end();
    bool sawText = false;
    bool sawLine = false;
    for (const CtPaintCmd& cmd : rec.commands()) {
        if (cmd.type == crisp::ui::CtPaintCmdType::kDrawText)
            sawText = true;
        if (cmd.type == crisp::ui::CtPaintCmdType::kDrawLine)
            sawLine = true;
    }
    EXPECT_TRUE(sawText);
    EXPECT_TRUE(sawLine);
}

TEST_CASE(slider_track_click_bypasses_step_quantization)
{
    auto root = CtWidgetBase::create();
    auto slider = CtSlider::create(root, CtAbstractSlider::Orientation::kHorizontal);
    slider->setGeometry(CtRect{0, 0, 80, 16});
    EXPECT_EQ(slider->minimum(), 0);
    EXPECT_EQ(slider->maximum(), 100);
    EXPECT_EQ(slider->value(), 0);

    std::vector<int> values;
    std::vector<int> moved;
    CtHandlerToken vToken = slider->onValueChanged(
        [&](CtEvent<CtValueChangedPayload>& ev) {
            values.push_back(ev.payload().value);
            ev.accept();
        });
    CtHandlerToken mToken = slider->onSliderMoved(
        [&](CtEvent<CtSliderMovedPayload>& ev) {
            moved.push_back(ev.payload().value);
            ev.accept();
        });

    click(slider, 40, 5); // min + round((40-8)*100/64) == 50
    EXPECT_EQ(values.size(), 1u);
    EXPECT_EQ(values[0], 50);
    click(slider, 10, 5); // round((10-8)*100/64) == 3
    EXPECT_EQ(values.size(), 2u);
    EXPECT_EQ(values[1], 3);
    EXPECT_EQ(moved.size(), 0u); // click never emits M

    // Drag: value=3 puts the thumb at x=10; press there, then move to x=72.
    sendMouse(slider, CtMouseAction::kPress, 10, 5);
    sendMouse(slider, CtMouseAction::kMove, 72, 5);
    sendMouse(slider, CtMouseAction::kRelease, 72, 5);
    EXPECT_EQ(moved.size(), 1u);
    EXPECT_EQ(values.size(), 3u);
    EXPECT_EQ(values[2], moved[0]);
    EXPECT_TRUE(values[2] >= 95); // round((72-8)*100/64) == 100
}

TEST_CASE(abstract_slider_range_step_and_key_input)
{
    auto root = CtWidgetBase::create();
    auto slider = CtSlider::create(root, CtAbstractSlider::Orientation::kVertical,
                                   10, 20, 15);
    slider->setSingleStep(3);
    slider->setPageStep(5);
    sendKey(slider, CtKeyButton::kArrowUp);
    EXPECT_EQ(slider->value(), 12);
    sendKey(slider, CtKeyButton::kPageDown);
    EXPECT_EQ(slider->value(), 17);
    sendKey(slider, CtKeyButton::kPageDown);
    EXPECT_EQ(slider->value(), 20); // saturates
    sendKey(slider, CtKeyButton::kHome);
    EXPECT_EQ(slider->value(), 10);
    sendKey(slider, CtKeyButton::kEnd);
    EXPECT_EQ(slider->value(), 20);
    slider->setRange(50, 40); // normalized by swap
    EXPECT_EQ(slider->minimum(), 40);
    EXPECT_EQ(slider->maximum(), 50);
    EXPECT_EQ(slider->value(), 40); // clamped to the new minimum
    slider->stepBy(INT_MAX);        // 64-bit saturation, no UB
    EXPECT_EQ(slider->value(), 50);

    // Paint commands are bounded (5 ticks + groove + thumb).
    CtCmdRecorder rec(CtSize{20, 80});
    auto painter = std::make_unique<CtPainter>();
    EXPECT_TRUE(painter->begin(rec));
    paintWidget(slider, *painter, CtRect{0, 0, 20, 80});
    painter->end();
    EXPECT_TRUE(rec.commands().size() <= 8u);
    EXPECT_FALSE(painter->overflowed());
}

TEST_CASE(progress_bar_value_text_and_paint)
{
    auto root = CtWidgetBase::create();
    auto bar = CtProgressBar::create(root, 0, 100, 0);
    EXPECT_EQ(bar->percentageText(), u"0%");
    std::vector<int> values;
    CtHandlerToken token = bar->onValueChanged(
        [&](CtEvent<CtValueChangedPayload>& ev) {
            values.push_back(ev.payload().value);
            ev.accept();
        });
    bar->setValue(75);
    EXPECT_EQ(bar->value(), 75);
    EXPECT_EQ(bar->percentageText(), u"75%");
    EXPECT_EQ(values.size(), 1u);
    EXPECT_EQ(values[0], 75);
    bar->setValue(200);
    EXPECT_EQ(bar->value(), 100);
    EXPECT_EQ(bar->percentageText(), u"100%");
    bar->setRange(-10, 10);
    EXPECT_EQ(bar->value(), 10);
    EXPECT_EQ(bar->percentageText(), u"100%");

    CtCmdRecorder rec(CtSize{60, 16});
    auto painter = std::make_unique<CtPainter>();
    EXPECT_TRUE(painter->begin(rec));
    paintWidget(bar, *painter, CtRect{0, 0, 60, 16});
    painter->end();
    bool sawText = false;
    for (const CtPaintCmd& cmd : rec.commands())
        if (cmd.type == crisp::ui::CtPaintCmdType::kDrawText)
            sawText = true;
    EXPECT_TRUE(sawText);
    bar->setTextVisible(false);
    auto painter2 = std::make_unique<CtPainter>();
    EXPECT_TRUE(painter2->begin(rec));
    paintWidget(bar, *painter2, CtRect{0, 0, 60, 16});
    painter2->end();
    for (const CtPaintCmd& cmd : rec.commands())
        EXPECT_TRUE(cmd.type != crisp::ui::CtPaintCmdType::kDrawText);
}

TEST_CASE(w1b_value_change_hot_path_allocates_zero)
{
    auto root = CtWidgetBase::create();
    auto bar = CtProgressBar::create(root);
    auto slider = CtSlider::create(root);
    bar->setValue(10);
    slider->setValue(10);
    g_allocCount.store(0, std::memory_order_relaxed);
    g_counting.store(true, std::memory_order_relaxed);
    for (int i = 0; i < 20; ++i) {
        bar->setValue(i * 3);
        slider->setValue(i * 3);
    }
    g_counting.store(false, std::memory_order_relaxed);
    EXPECT_EQ(g_allocCount.load(std::memory_order_relaxed), 0u);
}

TEST_CASE(slider_drag_emits_moved_before_value_changed)
{
    auto root = CtWidgetBase::create();
    auto slider = CtSlider::create(root);
    slider->setGeometry(CtRect{0, 0, 80, 16});
    std::vector<std::string> order;
    CtHandlerToken mToken = slider->onSliderMoved(
        [&](CtEvent<CtSliderMovedPayload>& ev) {
            order.push_back("M");
            ev.accept();
        });
    CtHandlerToken vToken = slider->onValueChanged(
        [&](CtEvent<CtValueChangedPayload>& ev) {
            order.push_back("V");
            ev.accept();
        });
    sendMouse(slider, CtMouseAction::kPress, 8, 5); // thumb at value 0
    sendMouse(slider, CtMouseAction::kMove, 40, 5);
    sendMouse(slider, CtMouseAction::kRelease, 40, 5);
    EXPECT_EQ(order.size(), 2u);
    EXPECT_EQ(order[0], "M");
    EXPECT_EQ(order[1], "V");
    EXPECT_EQ(slider->value(), 50);
}

TEST_CASE(w1b_extreme_range_drag_does_not_overflow)
{
    auto root = CtWidgetBase::create();
    auto slider = CtSlider::create(root,
        CtAbstractSlider::Orientation::kHorizontal, INT_MIN, INT_MAX, 0);
    slider->setGeometry(CtRect{0, 0, 80, 16});
    sendMouse(slider, CtMouseAction::kPress, 40, 5); // thumb near mid-range
    sendMouse(slider, CtMouseAction::kMove, INT_MIN, 5);
    sendMouse(slider, CtMouseAction::kRelease, INT_MIN, 5);
    EXPECT_EQ(slider->value(), INT_MIN);
    sendMouse(slider, CtMouseAction::kPress, 8, 5);
    sendMouse(slider, CtMouseAction::kMove, INT_MAX, 5);
    sendMouse(slider, CtMouseAction::kRelease, INT_MAX, 5);
    EXPECT_EQ(slider->value(), INT_MAX);
}

TEST_CASE(w1b_size_hints_and_frame_shapes)
{
    auto root = CtWidgetBase::create();
    CtCmdRecorder rec(CtSize{80, 30});
    auto frame = CtFrame::create(root, CtFrame::Shape::kNoFrame, 3);
    auto group = CtGroupBox::create(root, u"Title", true);
    auto slider = CtSlider::create(root);
    auto bar = CtProgressBar::create(root);
    EXPECT_TRUE(frame->sizeHint(rec).width > 0);
    EXPECT_TRUE(group->sizeHint(rec).width > 0);
    EXPECT_TRUE(slider->sizeHint(rec).width > 0);
    EXPECT_TRUE(bar->sizeHint(rec).height > 0);

    auto painter = std::make_unique<CtPainter>();
    EXPECT_TRUE(painter->begin(rec));
    paintWidget(frame, *painter, CtRect{0, 0, 80, 30});
    painter->end();
    EXPECT_EQ(rec.commands().size(), 0u); // kNoFrame draws nothing

    frame->setShape(CtFrame::Shape::kPanel);
    auto painter2 = std::make_unique<CtPainter>();
    EXPECT_TRUE(painter2->begin(rec));
    paintWidget(frame, *painter2, CtRect{0, 0, 80, 30});
    painter2->end();
    EXPECT_EQ(rec.commands().size(), 9u); // background + 2 outlines

    auto painter3 = std::make_unique<CtPainter>();
    EXPECT_TRUE(painter3->begin(rec));
    paintWidget(slider, *painter3, CtRect{0, 0, 10, 16}); // empty track
    painter3->end();
    EXPECT_EQ(rec.commands().size(), 0u);
}

TEST_CASE(w1b_value_change_records_damage_trace_phase)
{
    auto root = CtWidgetBase::create();
    auto bar = CtProgressBar::create(root);
    bar->setGeometry(CtRect{0, 0, 60, 16});
    bar->setValue(75);
    crisp::ui::CtWidgetRecord out[8];
    const std::size_t n = bar->trace().copyOut(out, 8);
    EXPECT_GE(n, 1u);
    EXPECT_EQ(static_cast<int>(out[n - 1].phase),
              static_cast<int>(crisp::ui::CtWidgetPhase::kDamage));
}
