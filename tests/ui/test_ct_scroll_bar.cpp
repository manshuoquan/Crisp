// Unit tests: crisp::ui scroll bar (CtScrollBar, UI6 section 3.2).
//
// Covers: value clamping, the thumb-drag state machine (press/move/
// release injection), key stepping (Arrow/Page), the CtScrollChangedPayload
// semantic event, and per-pixel painting (track + thumb).
//
// Hand-written test doubles, no mock framework (project rule).

#include <climits>
#include <memory>

#include "ui/ct_scroll_bar.h"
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
using crisp::input::CtKeyAction;
using crisp::input::CtKeyButton;
using crisp::input::CtKeyPayload;
using crisp::input::CtMouseAction;
using crisp::input::CtMouseButton;
using crisp::input::CtMousePayload;
using crisp::input::CtScrollChangedPayload;
using crisp::ui::CtBasicStyle;
using crisp::ui::CtColor;
using crisp::ui::CtPaintBackendPixelBuffer;
using crisp::ui::CtPainter;
using crisp::ui::CtRect;
using crisp::ui::CtScrollBar;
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

TEST_CASE(scrollbar_defaults_and_clamping)
{
    auto root = CtWidgetBase::create();
    auto bar = CtScrollBar::create(root, CtScrollBar::Direction::kVertical);

    EXPECT_EQ(bar->value(), 0);
    EXPECT_EQ(bar->min(), 0);
    EXPECT_EQ(bar->max(), 0);

    // setValue clamps into [min, max].
    bar->setRange(0, 100);
    bar->setValue(150);
    EXPECT_EQ(bar->value(), 100);
    bar->setValue(-5);
    EXPECT_EQ(bar->value(), 0);
    bar->setValue(42);
    EXPECT_EQ(bar->value(), 42);
}

TEST_CASE(scrollbar_range_normalizes_and_clamps_value)
{
    auto root = CtWidgetBase::create();
    auto bar = CtScrollBar::create(root, CtScrollBar::Direction::kVertical);

    // Degenerate caller range (min > max) is swapped, not accepted.
    bar->setRange(100, 0);
    EXPECT_EQ(bar->min(), 0);
    EXPECT_EQ(bar->max(), 100);

    // A value outside the NEW range is clamped + reported via the event.
    bar->setRange(10, 20);
    bar->setValue(50);
    EXPECT_EQ(bar->value(), 20);

    // A new range that excludes the current value clamps it back.
    bar->setRange(30, 40);
    EXPECT_EQ(bar->value(), 30);
}

TEST_CASE(scrollbar_drag_state_machine_moves_value)
{
    auto root = CtWidgetBase::create();
    root->setGeometry(CtRect{0, 0, 200, 200});
    auto bar = CtScrollBar::create(root, CtScrollBar::Direction::kHorizontal);
    bar->setGeometry(CtRect{0, 0, 200, 16});
    bar->setRange(0, 100);

    // Press ON the thumb: the drag starts. The thumb geometry for
    // value=0: thumbLen = (200*16)/100 = 32, usable = 200-32 = 168,
    // pos = 0, so the thumb spans [0, 32) on the x axis. Press at x=4
    // (inside, grab offset 4).
    CtMousePayload press;
    press.action = CtMouseAction::kPress;
    press.x = 4;
    press.y = 8;
    press.button = CtMouseButton::kPrimary;
    sendMouse(bar, press);

    // Move to x=92: the grab offset is 4, so the thumb start becomes 88;
    // value = round(88/168 * 100) = 52.
    CtMousePayload move;
    move.action = CtMouseAction::kMove;
    move.x = 92;
    move.y = 8;
    sendMouse(bar, move);
    EXPECT_EQ(bar->value(), 52);

    // Release: the drag ends (a subsequent move does NOT move the value).
    CtMousePayload release;
    release.action = CtMouseAction::kRelease;
    release.x = 92;
    release.y = 8;
    sendMouse(bar, release);
    CtMousePayload move2;
    move2.action = CtMouseAction::kMove;
    move2.x = 180;
    move2.y = 8;
    sendMouse(bar, move2);
    EXPECT_EQ(bar->value(), 52);
}

TEST_CASE(scrollbar_press_outside_thumb_is_not_a_drag)
{
    auto root = CtWidgetBase::create();
    auto bar = CtScrollBar::create(root, CtScrollBar::Direction::kHorizontal);
    bar->setGeometry(CtRect{0, 0, 200, 16});
    bar->setRange(0, 100);

    // Press at x=180 (beyond the thumb [0,16)): no drag, no value change.
    CtMousePayload press;
    press.action = CtMouseAction::kPress;
    press.x = 180;
    press.y = 8;
    press.button = CtMouseButton::kPrimary;
    sendMouse(bar, press);
    EXPECT_EQ(bar->value(), 0);

    CtMousePayload move;
    move.action = CtMouseAction::kMove;
    move.x = 100;
    move.y = 8;
    sendMouse(bar, move);
    EXPECT_EQ(bar->value(), 0);
}

TEST_CASE(scrollbar_key_stepping)
{
    auto root = CtWidgetBase::create();
    auto bar = CtScrollBar::create(root, CtScrollBar::Direction::kVertical);
    bar->setRange(0, 100);
    bar->setStep(10);

    sendKey(bar, CtKeyButton::kArrowDown);
    EXPECT_EQ(bar->value(), 10);
    sendKey(bar, CtKeyButton::kArrowDown);
    EXPECT_EQ(bar->value(), 20);
    sendKey(bar, CtKeyButton::kArrowUp);
    EXPECT_EQ(bar->value(), 10);

    // Page keys: step * 5.
    sendKey(bar, CtKeyButton::kPageDown);
    EXPECT_EQ(bar->value(), 60);
    sendKey(bar, CtKeyButton::kPageUp);
    EXPECT_EQ(bar->value(), 10);

    // Horizontal bar: Left/Right map to the same value axis.
    auto hbar = CtScrollBar::create(root, CtScrollBar::Direction::kHorizontal);
    hbar->setRange(0, 100);
    hbar->setStep(5);
    sendKey(hbar, CtKeyButton::kArrowRight);
    EXPECT_EQ(hbar->value(), 5);
    sendKey(hbar, CtKeyButton::kArrowLeft);
    EXPECT_EQ(hbar->value(), 0);

    // Clamped at the ends.
    sendKey(hbar, CtKeyButton::kPageDown);
    EXPECT_EQ(hbar->value(), 25);
    for (int i = 0; i < 10; ++i)
        sendKey(hbar, CtKeyButton::kPageDown);
    EXPECT_EQ(hbar->value(), 100);
}

TEST_CASE(scrollbar_release_legs_do_not_step)
{
    auto root = CtWidgetBase::create();
    auto bar = CtScrollBar::create(root, CtScrollBar::Direction::kVertical);
    bar->setRange(0, 100);

    CtKeyPayload p;
    p.action = CtKeyAction::kRelease; // releases never move
    p.key = CtKeyButton::kArrowDown;
    CtEvent<CtKeyPayload> ev(CtEventOrigin::kSystem, p);
    bar->dispatchInput(ev);
    EXPECT_EQ(bar->value(), 0);
}

TEST_CASE(scrollbar_scroll_changed_payload_fields)
{
    auto root = CtWidgetBase::create();
    auto bar = CtScrollBar::create(root, CtScrollBar::Direction::kVertical);
    bar->setRange(0, 100);

    int events = 0;
    int lastValue = -1;
    auto token = bar->onScrollChanged(
        [&](CtEvent<CtScrollChangedPayload>& ev) {
            ++events;
            lastValue = ev.payload().value;
            EXPECT_EQ(ev.payload().min, 0);
            EXPECT_EQ(ev.payload().max, 100);
            ev.accept();
        });

    bar->setValue(30);
    EXPECT_EQ(events, 1);
    EXPECT_EQ(lastValue, 30);

    bar->setValue(30); // no change: no event
    EXPECT_EQ(events, 1);

    bar->setValue(999); // clamped + emitted
    EXPECT_EQ(events, 2);
    EXPECT_EQ(lastValue, 100);
}

TEST_CASE(scrollbar_paints_track_and_thumb)
{
    auto root = CtWidgetBase::create();
    auto bar = CtScrollBar::create(root, CtScrollBar::Direction::kHorizontal);
    bar->setGeometry(CtRect{0, 0, 120, 16});
    bar->setRange(0, 100);
    bar->setValue(50);

    CtPaintBackendPixelBuffer backend(CtSize{120, 16});
    auto painter = std::make_unique<crisp::ui::CtPainter>();
    EXPECT_TRUE(painter->begin(backend));
    bar->paint(*painter, bar->geometry());
    painter->end();

    // The track is the full widget surface (extended style color).
    EXPECT_EQ(backend.pixel(119, 0), CtBasicStyle::kDefaultExtended.scrollTrack);

    // The thumb: value=50, trackLen=120, range=100. thumbLen = max(16,
    // 120*16/100=19) = 19. usable = 101. pos = (50*101)/100 = 50.
    // The thumb spans x in [50, 69); assert inside + outside.
    const CtColor thumbPx = backend.pixel(55, 8);
    EXPECT_EQ(thumbPx, CtBasicStyle::kDefaultExtended.scrollThumb);
    const CtColor trackPx = backend.pixel(100, 8); // beyond the thumb end
    EXPECT_EQ(trackPx, CtBasicStyle::kDefaultExtended.scrollTrack);
}

TEST_CASE(scrollbar_empty_range_fills_track)
{
    auto root = CtWidgetBase::create();
    auto bar = CtScrollBar::create(root, CtScrollBar::Direction::kHorizontal);
    bar->setGeometry(CtRect{0, 0, 120, 16});
    // max == min: the whole track is the thumb (nothing to drag).
    const CtRect thumb = bar->thumbRect(bar->geometry());
    EXPECT_EQ(thumb.x, 0);
    EXPECT_EQ(thumb.y, 0);
    EXPECT_EQ(thumb.width, 120);
    EXPECT_EQ(thumb.height, 16);
}

TEST_CASE(scrollbar_narrow_track_clamps_thumb_into_bounds)
{
    auto root = CtWidgetBase::create();
    auto bar = CtScrollBar::create(root, CtScrollBar::Direction::kHorizontal);
    // A track NARROWER than the minimum thumb length (16px): the thumb
    // must be clamped into the track (WARN-4) -?the geometry stays inside
    // the widget rect and the drag math never produces a negative usable
    // span.
    bar->setGeometry(CtRect{0, 0, 8, 16});
    bar->setRange(0, 100);
    bar->setValue(50);

    const CtRect thumb = bar->thumbRect(bar->geometry());
    EXPECT_EQ(thumb.width, 8);   // clamped to the track length
    EXPECT_GE(thumb.x, 0);
    EXPECT_LE(thumb.x + thumb.width, 8); // fully inside the widget
    EXPECT_EQ(thumb.height, 16);
    EXPECT_EQ(bar->value(), 50); // setValue unaffected by the clamp

    // A press on the (full-width) thumb is a valid drag start; a move is
    // a no-op (usable == 0 -?nothing to drag).
    CtMousePayload press;
    press.action = CtMouseAction::kPress;
    press.x = 4;
    press.y = 8;
    press.button = CtMouseButton::kPrimary;
    sendMouse(bar, press);
    CtMousePayload move;
    move.action = CtMouseAction::kMove;
    move.x = 7;
    move.y = 8;
    sendMouse(bar, move);
    EXPECT_EQ(bar->value(), 50);
}

TEST_CASE(scrollbar_extreme_range_drag_does_not_overflow)
{
    // A range spanning the whole int domain: the drag mapping computes the
    // relative value in 64 bits and CLAMPS it to [0, range] before the
    // narrowing cast. Without the clamp the cast would be signed-overflow
    // UB (and the bar would jump to a wrapped value).
    auto root = CtWidgetBase::create();
    auto bar = CtScrollBar::create(root, CtScrollBar::Direction::kHorizontal);
    bar->setGeometry(CtRect{0, 0, 200, 16});
    bar->setRange(INT_MIN, INT_MAX);
    bar->setValue(0);

    const CtRect thumb = bar->thumbRect(bar->geometry());
    EXPECT_TRUE(thumb.width > 0);
    // Start a drag on the thumb, then move far beyond the track's end.
    CtMousePayload press;
    press.action = CtMouseAction::kPress;
    press.x = thumb.x + 1;
    press.y = 8;
    press.button = CtMouseButton::kPrimary;
    sendMouse(bar, press);

    CtMousePayload move;
    move.action = CtMouseAction::kMove;
    move.x = 100000; // way past the right edge
    move.y = 8;
    sendMouse(bar, move);
    EXPECT_EQ(bar->value(), INT_MAX); // clamped, not wrapped

    move.x = -100000; // and far past the left edge
    sendMouse(bar, move);
    EXPECT_EQ(bar->value(), INT_MIN);

    CtMousePayload release;
    release.action = CtMouseAction::kRelease;
    release.x = 0;
    release.y = 8;
    sendMouse(bar, release);
}

TEST_CASE(scrollbar_size_hint_falls_back_to_thickness_constant)
{
    // A style that leaves CtExtendedControlStyle at its zero default must
    // not collapse the bar: sizeHint falls back to kScrollBarThicknessPx.
    auto root = CtWidgetBase::create();
    auto bar = CtScrollBar::create(root, CtScrollBar::Direction::kHorizontal);

    CtPaintBackendPixelBuffer backend(CtSize{200, 50});
    const CtSize hint = bar->sizeHint(backend);
    const CtSize frame = CtBasicStyle{}.sizeHint(*bar);
    EXPECT_EQ(hint.height, crisp::ui::kScrollBarThicknessPx + frame.height);
    EXPECT_TRUE(hint.width > 0);
}

TEST_CASE(scrollbar_drag_works_at_nonzero_offset)
{
    // MUST (audit): the drag hit-test must use the LOCAL rect. With the bar
    // placed at a non-zero parent origin, the payload (widget-local) must
    // still hit the thumb ? feeding geometry() into thumbRect() would
    // offset the hit-test and the drag would never start.
    auto root = CtWidgetBase::create();
    auto bar = CtScrollBar::create(root, CtScrollBar::Direction::kHorizontal);
    bar->setGeometry(CtRect{40, 40, 120, 16});
    bar->setRange(0, 100);
    bar->setValue(0);

    const CtRect local{0, 0, 120, 16};
    const CtRect thumb = bar->thumbRect(local);
    EXPECT_EQ(thumb.x, 0); // value 0 => thumb at the track start

    CtMousePayload press;
    press.action = CtMouseAction::kPress;
    press.x = thumb.x + 2;
    press.y = 8;
    press.button = CtMouseButton::kPrimary;
    sendMouse(bar, press);

    CtMousePayload move;
    move.action = CtMouseAction::kMove;
    move.x = 60;
    move.y = 8;
    sendMouse(bar, move);
    EXPECT_TRUE(bar->value() > 0); // the drag started and moved the value

    CtMousePayload release;
    release.action = CtMouseAction::kRelease;
    release.x = 60;
    release.y = 8;
    sendMouse(bar, release);
    const int afterRelease = bar->value();
    move.x = 90;
    sendMouse(bar, move); // release ended the drag: no further movement
    EXPECT_EQ(bar->value(), afterRelease);
}

} // namespace (anonymous)
