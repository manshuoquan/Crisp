// test_x11_platform.cpp - B-UI2 X11 native platform tests.
// Synthetic mapper cases need no X server; the window contract case runs
// under Xvfb in CI. Hand-written test doubles, no mock framework.

#include <chrono>
#include <cstdio>

#include "alloc_counter.h"
#include "event/ct_queue.h"
#include "event/ct_type_key.h"
#include "test_harness.h"
#include "ui/ct_input_mapper.h"
#include "ui/platform/x11/ct_platform_window_x11.h"
#include "ui/platform/x11/ct_x11_event_source.h"
#include "ui/platform/x11/ct_x11_mapper.h"
#include "ui/platform/x11/ct_x11_types.h"

using crisp::input::CtKeyButton;
using crisp::input::CtMouseAction;
using crisp::input::CtMouseButton;
using crisp::input::CtMouseButtons;
using crisp::ui::platform::CtDblClickState;
using crisp::ui::platform::CtInputMapperResult;
using crisp::ui::x11::CtX11Msg;
using crisp::ui::x11::CtX11MsgType;
using crisp::ui::x11::CtX11TimeAnchor;

namespace {

TEST_CASE(x11_mapper_mouse_press_release)
{
    CtDblClickState dbl;
    const crisp::ui::CtSize size{800, 600};

    CtX11Msg down;
    down.type = CtX11MsgType::kButtonPress;
    down.button = 1;
    down.x = 10;
    down.y = 20;
    const CtInputMapperResult r1 =
        crisp::ui::x11::mapX11Mouse(down, size, dbl, CtX11TimeAnchor{});
    EXPECT_TRUE(crisp::ui::platform::isInput(r1));
    EXPECT_TRUE(std::holds_alternative<crisp::input::CtMousePayload>(r1));
    const auto& p1 = std::get<crisp::input::CtMousePayload>(r1);
    EXPECT_EQ(p1.action, CtMouseAction::kPress);
    EXPECT_EQ(p1.x, 10);
    EXPECT_EQ(p1.y, 20);
    EXPECT_EQ(*p1.button, CtMouseButton::kPrimary);

    CtX11Msg up = down;
    up.type = CtX11MsgType::kButtonRelease;
    const CtInputMapperResult r2 =
        crisp::ui::x11::mapX11Mouse(up, size, dbl, CtX11TimeAnchor{});
    const auto& p2 = std::get<crisp::input::CtMousePayload>(r2);
    EXPECT_EQ(p2.action, CtMouseAction::kRelease);
    EXPECT_TRUE(!p2.buttons.has(CtMouseButtons::kPrimary));
}

TEST_CASE(x11_mapper_key_normalizes_layout)
{
    CtX11Msg msg;
    msg.type = CtX11MsgType::kKeyPress;
    msg.keySym = 0x61; // XK_a -> kA (same semantic key as VK_A / Qt::Key_A)
    const CtInputMapperResult lower = crisp::ui::x11::mapX11Key(msg, false);
    EXPECT_EQ(std::get<crisp::input::CtKeyPayload>(lower).key,
              CtKeyButton::kA);

    msg.keySym = 0xff09; // XK_Tab
    const CtInputMapperResult tab = crisp::ui::x11::mapX11Key(msg, false);
    EXPECT_EQ(std::get<crisp::input::CtKeyPayload>(tab).key,
              CtKeyButton::kTab);

    msg.keySym = 0x01000000u; // not an X11 KeySym
    const CtInputMapperResult unknown = crisp::ui::x11::mapX11Key(msg, false);
    EXPECT_EQ(std::get<crisp::input::CtKeyPayload>(unknown).key,
              CtKeyButton::kUnknown);
}

TEST_CASE(x11_mapper_nonprinting_table)
{
    struct Row {
        std::uint32_t keySym;
        CtKeyButton expected;
    };
    const Row rows[] = {
        {0xffbe, CtKeyButton::kF1},
        {0xffc9, CtKeyButton::kF12},
        {0xff52, CtKeyButton::kArrowUp},
        {0xff54, CtKeyButton::kArrowDown},
        {0xff0d, CtKeyButton::kEnter},
        {0xff1b, CtKeyButton::kEscape},
        {0x20, CtKeyButton::kSpace},
    };
    CtX11Msg msg;
    msg.type = CtX11MsgType::kKeyPress;
    for (const Row& row : rows) {
        msg.keySym = row.keySym;
        const CtInputMapperResult r = crisp::ui::x11::mapX11Key(msg, false);
        EXPECT_EQ(std::get<crisp::input::CtKeyPayload>(r).key, row.expected);
    }
}

TEST_CASE(x11_mapper_auto_repeat_flag)
{
    CtX11Msg msg;
    msg.type = CtX11MsgType::kKeyPress;
    msg.keySym = 0x41;
    const CtInputMapperResult first = crisp::ui::x11::mapX11Key(msg, false);
    const CtInputMapperResult repeat = crisp::ui::x11::mapX11Key(msg, true);
    EXPECT_TRUE(!std::get<crisp::input::CtKeyPayload>(first).isAutoRepeat);
    EXPECT_TRUE(std::get<crisp::input::CtKeyPayload>(repeat).isAutoRepeat);
}

TEST_CASE(x11_timestamp_wrap_and_bounded)
{
    using clock = std::chrono::steady_clock;
    struct Row {
        std::uint32_t serverMs;
        std::uint32_t eventTime;
        std::uint32_t epoch;
        std::int64_t expectedMs;
    };
    const Row rows[] = {
        {1000u, 1005u, 0u, 5},
        {0xffff'fffbu, 0xffff'ffffu, 0u, 4},
        {0xffff'fffbu, 0u, 1u, 5},
        {0u, 0x7fff'ffffu, 0u, 0x7fff'ffffLL},
    };
    for (const Row& row : rows) {
        CtX11TimeAnchor anchor;
        anchor.m_steady = clock::now();
        anchor.m_platformMs = row.serverMs;
        anchor.m_lastPlatformMs = row.serverMs;
        anchor.m_anchored = true;
        anchor.m_epoch = row.epoch;
        const auto delta =
            crisp::ui::x11::convertX11Time(anchor, row.eventTime) -
            anchor.m_steady;
        const auto actualMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(delta)
                .count();
        if (actualMs != row.expectedMs) {
            std::printf("  x11 time row: server=%u event=%u epoch=%u "
                        "delta=%lld expected=%lld\n",
                        row.serverMs, row.eventTime, row.epoch,
                        static_cast<long long>(actualMs),
                        static_cast<long long>(row.expectedMs));
        }
        EXPECT_EQ(actualMs, row.expectedMs);
    }
}

TEST_CASE(input_mapper_timestamp_filled)
{
    using clock = std::chrono::steady_clock;
    crisp::ui::CtX11EventSource<crisp::ui::CtUiEventSet> source(nullptr, 0);
    const auto anchorSteady = clock::now();
    constexpr std::uint32_t serverNow = 0x1000u;
    source.setTimeAnchorForTest(anchorSteady, serverNow);
    crisp::event::CtQueue<crisp::ui::CtUiEventSet> queue;

    CtX11Msg msg;
    msg.type = CtX11MsgType::kButtonPress;
    msg.button = 1;
    msg.x = 3;
    msg.y = 4;
    msg.time = serverNow + 5u;
    source.injectMessageForTest(queue, msg, crisp::ui::CtSize{100, 100});

    crisp::event::CtPendingEventBase* base = nullptr;
    EXPECT_TRUE(queue.front(base));
    EXPECT_TRUE(base != nullptr);
    if (base == nullptr)
        return;
    auto* pending = static_cast<
        crisp::event::CtPendingEvent<crisp::ui::CtUiEventSet>*>(base);
    const auto& ev = std::get<
        crisp::event::CtEvent<crisp::input::CtMousePayload>>(
        pending->m_payload);
    const auto delta = ev.payload().timestamp - anchorSteady;
    EXPECT_TRUE(delta >= std::chrono::milliseconds(4));
    EXPECT_TRUE(delta <= std::chrono::milliseconds(6));
}

TEST_CASE(x11_source_wrap_detection)
{
    using clock = std::chrono::steady_clock;
    crisp::ui::CtX11EventSource<crisp::ui::CtUiEventSet> source(nullptr, 0);
    source.setTimeAnchorForTest(clock::now(), 0x9000'0000u);
    crisp::event::CtQueue<crisp::ui::CtUiEventSet> queue;
    CtX11Msg msg;
    msg.type = CtX11MsgType::kMotionNotify;
    msg.x = 1;
    msg.y = 1;
    const crisp::ui::CtSize size{100, 100};

    msg.time = 0x9000'0010u; // upper half, monotonic: no wrap
    source.injectMessageForTest(queue, msg, size);
    EXPECT_EQ(source.epochForTest(), static_cast<std::uint32_t>(0));
    msg.time = 0u; // true low-32-bit wrap
    source.injectMessageForTest(queue, msg, size);
    EXPECT_EQ(source.epochForTest(), static_cast<std::uint32_t>(1));
}

TEST_CASE(x11_source_wrap_strict_threshold)
{
    using clock = std::chrono::steady_clock;
    crisp::ui::CtX11EventSource<crisp::ui::CtUiEventSet> source(nullptr, 0);
    crisp::event::CtQueue<crisp::ui::CtUiEventSet> queue;
    CtX11Msg msg;
    msg.type = CtX11MsgType::kMotionNotify;
    msg.x = 1;
    msg.y = 1;
    const crisp::ui::CtSize size{100, 100};

    source.setTimeAnchorForTest(clock::now(), 0x9000'0000u);
    msg.time = 0x1000'0000u; // exactly 2^31 behind: no wrap
    source.injectMessageForTest(queue, msg, size);
    EXPECT_EQ(source.epochForTest(), static_cast<std::uint32_t>(0));

    source.setTimeAnchorForTest(clock::now(), 0x9000'0000u);
    msg.time = 0x0fff'ffffu; // one past 2^31 behind: wrap
    source.injectMessageForTest(queue, msg, size);
    EXPECT_EQ(source.epochForTest(), static_cast<std::uint32_t>(1));
}

TEST_CASE(x11_source_guard_repeat_and_unknown_trace)
{
    using clock = std::chrono::steady_clock;
    crisp::ui::CtX11EventSource<crisp::ui::CtUiEventSet> source(nullptr, 0);
    source.setTimeAnchorForTest(clock::now(), 1000);
    crisp::event::CtQueue<crisp::ui::CtUiEventSet> queue;

    {
        crisp::test::CtScopedAllocCounting counting;
        source.poll(queue); // inactive source: no Xlib call, no allocation
        EXPECT_EQ(counting.count(), static_cast<std::size_t>(0));
    }

    EXPECT_TRUE(!source.computeAutoRepeatForTest(0x41, false));
    EXPECT_TRUE(!source.computeAutoRepeatForTest(0x41, true));
    EXPECT_TRUE(source.computeAutoRepeatForTest(0x41, true));
    EXPECT_TRUE(!source.computeAutoRepeatForTest(0x41, false));

    CtX11Msg unknown;
    unknown.type = CtX11MsgType::kKeyPress;
    unknown.keySym = 0x01000000u;
    const std::size_t before = queue.trace().count();
    source.injectMessageForTest(queue, unknown, crisp::ui::CtSize{1, 1});
    EXPECT_TRUE(queue.trace().count() > before);
    EXPECT_EQ(source.activationDroppedForTest(), static_cast<std::size_t>(0));
}

TEST_CASE(x11_mapper_hot_path_does_not_allocate)
{
    CtDblClickState dbl;
    const crisp::ui::CtSize size{800, 600};
    CtX11Msg msg;
    msg.type = CtX11MsgType::kMotionNotify;
    msg.x = 1;
    msg.y = 2;
    crisp::test::CtScopedAllocCounting counting;
    for (int i = 0; i < 64; ++i) {
        (void)crisp::ui::x11::mapX11Mouse(msg, size, dbl, CtX11TimeAnchor{});
        (void)crisp::ui::x11::mapX11Key(msg, false);
    }
    EXPECT_EQ(counting.count(), static_cast<std::size_t>(0));
}

TEST_CASE(x11_window_contract)
{
    crisp::ui::CtPlatformWindowX11 window("crisp-ui3-x11", 200, 100);
    EXPECT_TRUE(!window.isNull());
    EXPECT_TRUE(window.eventSource() != nullptr);
    EXPECT_TRUE(!window.closeRequested());
    window.show();
    const crisp::ui::CtSize size = window.surfaceSize();
    EXPECT_TRUE(size.width > 0);
    EXPECT_TRUE(size.height > 0);
    window.hide();
}

} // namespace
