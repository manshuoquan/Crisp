// test_wayland_event_source.cpp - W-UI3 pure-logic event source tests.
// No compositor is required: native listeners are not attached. Messages are
// injected through test hooks; the scoped zero-allocation assertion covers
// only callback->ring->mapper->payload construction (CtQueue::push excluded).
// Hand-written test doubles, no mock framework.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <variant>

#include "alloc_counter.h"
#include "event/ct_queue.h"
#include "event/ct_type_key.h"
#include "test_harness.h"
#include "ui/ct_input_mapper.h"
#include "ui/platform/wayland/ct_wayland_event_source.h"
#include "ui/platform/wayland/ct_wayland_mapper.h"
#include "ui/platform/wayland/ct_wayland_types.h"

using crisp::input::CtKeyButton;
using crisp::input::CtKeyPayload;
using crisp::input::CtMousePayload;
using crisp::input::CtMouseScrollUnit;
using crisp::input::CtMouseButtons;
using crisp::input::CtModifiers;
using crisp::ui::CtUiEventSet;
using crisp::ui::CtWaylandEventSource;
using crisp::ui::CtSize;
using crisp::ui::wayland::CtWaylandMsg;
using crisp::ui::wayland::CtWaylandMsgType;
using crisp::ui::wayland::CtWaylandMsgRing;
using crisp::ui::wayland::mapWaylandKey;
using crisp::ui::wayland::mapWaylandMouse;
using crisp::ui::wayland::normalizeWaylandKeySym;
using crisp::ui::platform::CtDblClickState;
using crisp::ui::platform::CtPlatformTimeAnchor;

namespace {

constexpr std::size_t kPendingCapacity = 8u;
constexpr std::uint64_t kWrapMs = 0x1'0000'0000ULL;

void* fakeDisplay() noexcept {
    return reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x1000u));
}

CtWaylandMsg makeMessage(CtWaylandMsgType type, std::uint32_t time = 0u) {
    CtWaylandMsg msg;
    msg.type = type;
    msg.time = time;
    return msg;
}

CtWaylandMsg makeConfigure(std::uint32_t serial, int width, int height,
                           bool active) {
    CtWaylandMsg msg = makeMessage(CtWaylandMsgType::kConfigure);
    msg.serial = serial;
    msg.x = width;
    msg.y = height;
    msg.state = active ? 1u : 0u;
    return msg;
}

struct ConfigureCapture final {
    int m_calls = 0;
    std::uint32_t m_serial = 0;
    int m_width = 0;
    int m_height = 0;
};

void captureConfigure(void* data, std::uint32_t serial, int width,
                      int height) noexcept {
    auto* capture = static_cast<ConfigureCapture*>(data);
    if (capture == nullptr)
        return;
    ++capture->m_calls;
    capture->m_serial = serial;
    capture->m_width = width;
    capture->m_height = height;
}

} // namespace

TEST_CASE(wayland_mapper_keysym_table)
{
    EXPECT_EQ(normalizeWaylandKeySym('a'), static_cast<std::uint32_t>('A'));
    EXPECT_EQ(normalizeWaylandKeySym('Z'), static_cast<std::uint32_t>('Z'));
    EXPECT_EQ(normalizeWaylandKeySym('0'), static_cast<std::uint32_t>('0'));
    EXPECT_EQ(normalizeWaylandKeySym(0x20u), 0x20u);
    // Semantic keysyms above 0xff00 are preserved verbatim.
    const std::uint32_t semantic[] = {
        0xff09u, 0xffbeu, 0xffc9u, 0xff51u, 0xff52u, 0xff53u, 0xff54u,
        0xff0du, 0xff08u, 0xffffu, 0xff63u, 0xff50u, 0xff57u, 0xff55u,
        0xff56u, 0xff1bu, 0xffe5u,
    };
    for (std::uint32_t sym : semantic)
        EXPECT_EQ(normalizeWaylandKeySym(sym), sym);
    // Unicode keysyms are unmapped -> kUnknown -> async drop.
    EXPECT_EQ(normalizeWaylandKeySym(0x0100'0000u), 0u);
}

TEST_CASE(wayland_mapper_semantic_key_table)
{
    struct Row {
        std::uint32_t m_sym;
        CtKeyButton m_key;
    };
    const Row rows[] = {
        {0xff09u, CtKeyButton::kTab},      {0xffbeu, CtKeyButton::kF1},
        {0xffbfu, CtKeyButton::kF2},       {0xffc0u, CtKeyButton::kF3},
        {0xffc1u, CtKeyButton::kF4},       {0xffc2u, CtKeyButton::kF5},
        {0xffc3u, CtKeyButton::kF6},       {0xffc4u, CtKeyButton::kF7},
        {0xffc5u, CtKeyButton::kF8},       {0xffc6u, CtKeyButton::kF9},
        {0xffc7u, CtKeyButton::kF10},      {0xffc8u, CtKeyButton::kF11},
        {0xffc9u, CtKeyButton::kF12},      {0xff51u, CtKeyButton::kArrowLeft},
        {0xff52u, CtKeyButton::kArrowUp},  {0xff0du, CtKeyButton::kEnter},
        {0xff08u, CtKeyButton::kBackspace},{0xffffu, CtKeyButton::kDelete},
        {0xff63u, CtKeyButton::kInsert},   {0xff1bu, CtKeyButton::kEscape},
        {0x20u, CtKeyButton::kSpace},      {0x41u, CtKeyButton::kA},
        {0x31u, CtKeyButton::kD1},
    };
    for (const Row& row : rows) {
        CtWaylandMsg msg = makeMessage(CtWaylandMsgType::kKeyPress);
        msg.keySym = row.m_sym;
        const auto result = mapWaylandKey(msg, false, CtModifiers{});
        EXPECT_TRUE(std::holds_alternative<CtKeyPayload>(result));
        if (std::holds_alternative<CtKeyPayload>(result))
            EXPECT_EQ(std::get<CtKeyPayload>(result).key, row.m_key);
    }
}

TEST_CASE(wayland_mapper_scroll_fields)
{
    CtDblClickState dbl;
    const CtSize size{800, 600};
    const CtPlatformTimeAnchor anchor{};

    CtWaylandMsg axis120 = makeMessage(CtWaylandMsgType::kAxisValue120, 10u);
    axis120.axis = 1;
    axis120.axisValue120 = 240;
    const auto step = mapWaylandMouse(axis120, size, dbl, anchor,
                                      CtMouseButtons{});
    EXPECT_TRUE(std::holds_alternative<CtMousePayload>(step));
    if (std::holds_alternative<CtMousePayload>(step)) {
        const auto& payload = std::get<CtMousePayload>(step);
        EXPECT_EQ(payload.scrollDeltaY, 240);
        EXPECT_EQ(payload.scrollDeltaX, 0);
        EXPECT_EQ(payload.scrollUnit, CtMouseScrollUnit::kStep120);
    }

    CtWaylandMsg legacy = makeMessage(CtWaylandMsgType::kAxis, 20u);
    legacy.axis = 0;
    legacy.axisValue = -15;
    const auto pixel = mapWaylandMouse(legacy, size, dbl, anchor,
                                       CtMouseButtons{});
    EXPECT_TRUE(std::holds_alternative<CtMousePayload>(pixel));
    if (std::holds_alternative<CtMousePayload>(pixel)) {
        const auto& payload = std::get<CtMousePayload>(pixel);
        EXPECT_EQ(payload.scrollDeltaX, -15);
        EXPECT_EQ(payload.scrollDeltaY, 0);
        EXPECT_EQ(payload.scrollUnit, CtMouseScrollUnit::kPixel);
    }
}

TEST_CASE(wayland_mapper_double_click_window)
{
    using crisp::input::CtMouseAction;
    CtDblClickState dbl;
    const CtSize size{800, 600};
    const CtPlatformTimeAnchor anchor{};
    CtWaylandMsg press = makeMessage(CtWaylandMsgType::kButtonPress, 100u);
    press.button = 0x110u;
    press.x = 40;
    press.y = 15;

    const auto first = mapWaylandMouse(press, size, dbl, anchor,
                                       CtMouseButtons{});
    EXPECT_TRUE(std::get<CtMousePayload>(first).action == CtMouseAction::kPress);
    press.time = 550u; // +450ms, same position -> within 500ms/4px window
    const auto second = mapWaylandMouse(press, size, dbl, anchor,
                                        CtMouseButtons{});
    EXPECT_TRUE(std::get<CtMousePayload>(second).action ==
                CtMouseAction::kDblClick);

    press.time = 1051u; // +501ms from the previous press -> outside window
    const auto late = mapWaylandMouse(press, size, dbl, anchor,
                                      CtMouseButtons{});
    EXPECT_TRUE(std::get<CtMousePayload>(late).action == CtMouseAction::kPress);
    press.time = 1052u; // +1ms, but 5px away -> outside 4px distance
    press.x = 45;
    const auto distant = mapWaylandMouse(press, size, dbl, anchor,
                                         CtMouseButtons{});
    EXPECT_TRUE(std::get<CtMousePayload>(distant).action ==
                CtMouseAction::kPress);
}

TEST_CASE(wayland_source_time_filter_excludes_non_timestamp_types)
{
    using clock = std::chrono::steady_clock;
    CtWaylandEventSource<CtUiEventSet> source(fakeDisplay(), {});
    constexpr std::uint32_t anchorMs = 0xffff'fff0u;
    source.setTimeAnchorForTest(clock::now(), anchorMs);
    crisp::event::CtQueue<CtUiEventSet> queue;

    const CtWaylandMsgType excluded[] = {
        CtWaylandMsgType::kConfigure,      CtWaylandMsgType::kClose,
        CtWaylandMsgType::kKeymap,         CtWaylandMsgType::kRepeatInfo,
        CtWaylandMsgType::kOther,          CtWaylandMsgType::kFrame,
        CtWaylandMsgType::kEnter,          CtWaylandMsgType::kLeave,
        CtWaylandMsgType::kAxisValue120,
    };
    for (CtWaylandMsgType type : excluded) {
        CtWaylandMsg msg = makeMessage(type, 12345u);
        source.injectMessageForTest(queue, msg, CtSize{100, 100});
        EXPECT_EQ(source.lastPlatformMsForTest(), anchorMs);
    }
    EXPECT_EQ(source.epochForTest(), 0u);
}

TEST_CASE(wayland_source_time_zero_writeback_and_anchored)
{
    using clock = std::chrono::steady_clock;
    CtWaylandEventSource<CtUiEventSet> source(fakeDisplay(), {});
    crisp::event::CtQueue<CtUiEventSet> queue;
    const CtSize size{100, 100};
    CtWaylandMsg motion =
        makeMessage(CtWaylandMsgType::kMotion, 0xffff'fff0u);
    motion.x = 1;
    motion.y = 1;
    EXPECT_FALSE(source.isAnchoredForTest());
    source.injectMessageForTest(queue, motion, size);
    EXPECT_TRUE(source.isAnchoredForTest()); // anchored forever after first event
    EXPECT_EQ(source.lastPlatformMsForTest(), 0xffff'fff0u);

    motion.time = 0u; // legal post-wrap value: must be written back
    source.injectMessageForTest(queue, motion, size);
    EXPECT_EQ(source.lastPlatformMsForTest(), 0u);
    EXPECT_TRUE(source.isAnchoredForTest());
    EXPECT_EQ(source.epochForTest(), 1u);
}

TEST_CASE(wayland_source_wrap_strict_threshold)
{
    using clock = std::chrono::steady_clock;
    CtWaylandEventSource<CtUiEventSet> source(fakeDisplay(), {});
    crisp::event::CtQueue<CtUiEventSet> queue;
    CtWaylandMsg msg = makeMessage(CtWaylandMsgType::kMotion);
    msg.x = 1;
    msg.y = 1;
    const CtSize size{100, 100};

    source.setTimeAnchorForTest(clock::now(), 0x9000'0000u);
    msg.time = 0x1000'0000u; // exactly 2^31 behind: not a wrap
    source.injectMessageForTest(queue, msg, size);
    EXPECT_EQ(source.epochForTest(), 0u);

    source.setTimeAnchorForTest(clock::now(), 0x9000'0000u);
    msg.time = 0x0fff'ffffu; // one past 2^31 behind: wrap
    source.injectMessageForTest(queue, msg, size);
    EXPECT_EQ(source.epochForTest(), 1u);
    EXPECT_EQ(source.lastPlatformMsForTest(), msg.time);
}

TEST_CASE(wayland_source_wrap_jump_is_one_epoch)
{
    using clock = std::chrono::steady_clock;
    CtWaylandEventSource<CtUiEventSet> source(fakeDisplay(), {});
    const auto anchorSteady = clock::now();
    constexpr std::uint32_t anchorMs = 0xffff'fff0u;
    source.setTimeAnchorForTest(anchorSteady, anchorMs);
    source.activate();

    crisp::event::CtQueue<CtUiEventSet> queue;
    source.injectMessageForTest(queue, makeConfigure(1u, 640, 480, false),
                                CtSize{640, 480});
    CtWaylandMsg motion = makeMessage(CtWaylandMsgType::kMotion, 5u);
    motion.x = 10;
    motion.y = 20;
    source.enqueueNativeMessage(motion);

    CtMousePayload mouse{};
    CtKeyPayload key{};
    EXPECT_TRUE(source.prepareNextPayloadForTest(&mouse, &key));
    const auto naive = anchorSteady -
        std::chrono::milliseconds(static_cast<std::int64_t>(anchorMs)) +
        std::chrono::milliseconds(5);
    const auto jump = mouse.timestamp - naive;
    const auto expected = std::chrono::milliseconds(
        static_cast<std::int64_t>(kWrapMs));
    EXPECT_GE(jump, expected - std::chrono::milliseconds(200));
    EXPECT_LE(jump, expected + std::chrono::milliseconds(200));
    EXPECT_EQ(source.epochForTest(), 1u);
}

TEST_CASE(wayland_source_repeat_semantics)
{
    CtWaylandEventSource<CtUiEventSet> source(fakeDisplay(), {});
    source.activate();
    crisp::event::CtQueue<CtUiEventSet> queue;
    const CtSize size{100, 100};

    CtWaylandMsg repeatInfo = makeMessage(CtWaylandMsgType::kRepeatInfo);
    repeatInfo.state = 100u; // 100 repeats/second -> 10ms interval
    repeatInfo.x = 50;       // delay
    source.injectMessageForTest(queue, repeatInfo, size);
    EXPECT_EQ(source.repeatIntervalForTest(), 10); // rate is per-second
    EXPECT_EQ(source.activeRepeatCountForTest(), 0u);

    EXPECT_FALSE(source.computeAutoRepeatForTest(0x41u, true));
    EXPECT_EQ(source.activeRepeatCountForTest(), 1u);
    EXPECT_TRUE(source.computeAutoRepeatForTest(0x41u, true));
    EXPECT_EQ(source.activeRepeatCountForTest(), 1u); // timer not restarted
    EXPECT_FALSE(source.computeAutoRepeatForTest(0x41u, false));
    EXPECT_EQ(source.activeRepeatCountForTest(), 0u);

    repeatInfo.state = 0u;
    repeatInfo.x = 0; // repeat_info(0,0): disable self repeat
    source.injectMessageForTest(queue, repeatInfo, size);
    EXPECT_EQ(source.repeatIntervalForTest(), 0);
    EXPECT_FALSE(source.computeAutoRepeatForTest(0x42u, true));
    EXPECT_EQ(source.activeRepeatCountForTest(), 0u);
    EXPECT_TRUE(source.computeAutoRepeatForTest(0x42u, true));
    EXPECT_EQ(source.activeRepeatCountForTest(), 0u); // compositor repeat only
}

TEST_CASE(wayland_source_ring_and_pending_overflow)
{
    CtWaylandMsg msg = makeMessage(CtWaylandMsgType::kMotion);
    CtWaylandMsgRing ring;
    for (std::size_t i = 0; i + 1u < CtWaylandMsgRing::kCapacity; ++i)
        ring.push(msg);
    EXPECT_EQ(ring.m_dropped, 0u);
    EXPECT_TRUE(ring.pop(nullptr));
    ring.push(msg);
    EXPECT_EQ(ring.m_dropped, 0u);

    for (std::size_t i = 0; i < CtWaylandMsgRing::kCapacity + 8u; ++i)
        ring.push(msg);
    EXPECT_TRUE(ring.m_dropped > 0u); // overflow never grows the ring
    std::size_t popped = 0;
    while (ring.pop(nullptr))
        ++popped;
    EXPECT_TRUE(popped <= CtWaylandMsgRing::kCapacity);

    CtWaylandEventSource<CtUiEventSet> source(fakeDisplay(), {});
    for (std::size_t i = 0; i < kPendingCapacity + 5u; ++i)
        source.enqueueNativeMessage(msg); // before activate -> pending buffer
    EXPECT_EQ(source.activationDroppedForTest(), 5u);
}

TEST_CASE(wayland_source_axis_symmetric_suppression)
{
    CtWaylandEventSource<CtUiEventSet> source(fakeDisplay(), {});
    source.activate();
    crisp::event::CtQueue<CtUiEventSet> queue;
    const CtSize size{640, 480};
    source.injectMessageForTest(queue, makeConfigure(1u, 640, 480, false),
                                size);

    CtWaylandMsg value120 = makeMessage(CtWaylandMsgType::kAxisValue120, 10u);
    value120.axis = 1;
    value120.axisValue120 = 120;
    source.injectMessageForTest(queue, value120, size);
    const std::size_t firstCount = queue.size();

    CtWaylandMsg legacy = makeMessage(CtWaylandMsgType::kAxis, 11u);
    legacy.axis = 1;
    legacy.axisValue = 8;
    source.injectMessageForTest(queue, legacy, size);
    EXPECT_EQ(queue.size(), firstCount); // value120 won, legacy suppressed

    source.injectMessageForTest(queue, makeMessage(CtWaylandMsgType::kFrame),
                                size);
    source.injectMessageForTest(queue, legacy, size);
    EXPECT_EQ(queue.size(), firstCount + 1u); // new sequence: legacy wins
    source.injectMessageForTest(queue, value120, size);
    EXPECT_EQ(queue.size(), firstCount + 1u); // value120 now suppressed
}

TEST_CASE(wayland_source_axis_timeout_ends_sequence)
{
    CtWaylandEventSource<CtUiEventSet> source(fakeDisplay(), {});
    source.activate();
    crisp::event::CtQueue<CtUiEventSet> queue;
    const CtSize size{640, 480};

    CtWaylandMsg value120 = makeMessage(CtWaylandMsgType::kAxisValue120, 10u);
    value120.axis = 1;
    value120.axisValue120 = 120;
    source.injectMessageForTest(queue, value120, size);
    const std::size_t firstCount = queue.size();

    source.expireAxisSequenceForTest(); // >1000ms without frame/axis_stop
    CtWaylandMsg legacy = makeMessage(CtWaylandMsgType::kAxis, 11u);
    legacy.axis = 1;
    legacy.axisValue = 8;
    source.injectMessageForTest(queue, legacy, size);
    EXPECT_EQ(queue.size(), firstCount + 1u); // both sequences emit one event
}

TEST_CASE(wayland_source_configure_activation_close)
{
    CtWaylandEventSource<CtUiEventSet> source(fakeDisplay(), {});
    source.activate();
    crisp::event::CtQueue<CtUiEventSet> queue;
    ConfigureCapture capture;
    source.setConfigureHandler(&capture, &captureConfigure);

    source.injectMessageForTest(queue, makeConfigure(77u, 800, 600, true),
                                CtSize{800, 600});
    EXPECT_EQ(capture.m_calls, 1);
    EXPECT_EQ(capture.m_serial, 77u);
    EXPECT_EQ(capture.m_width, 800);
    EXPECT_EQ(capture.m_height, 600);
    EXPECT_TRUE(source.isActive());

    source.injectMessageForTest(queue, makeConfigure(78u, 0, 0, false),
                                CtSize{800, 600});
    EXPECT_FALSE(source.isActive()); // activation is authoritative each time

    source.injectMessageForTest(queue, makeMessage(CtWaylandMsgType::kClose),
                                CtSize{800, 600});
    EXPECT_TRUE(source.closeRequested());
}

TEST_CASE(wayland_source_unknown_key_records_drop)
{
    CtWaylandEventSource<CtUiEventSet> source(fakeDisplay(), {});
    crisp::event::CtQueue<CtUiEventSet> queue;
    CtWaylandMsg msg = makeMessage(CtWaylandMsgType::kKeyPress, 100u);
    msg.keySym = 0x0100'0000u; // Unicode keysym -> monostate

    const std::size_t before = queue.trace().count();
    source.injectMessageForTest(queue, msg, CtSize{100, 100});
    EXPECT_TRUE(queue.trace().count() > before);
    EXPECT_EQ(queue.size(), 0u); // no payload was enqueued
}

TEST_CASE(wayland_source_pending_survives_activate_and_replays)
{
    CtWaylandEventSource<CtUiEventSet> source(fakeDisplay(), {});
    crisp::event::CtQueue<CtUiEventSet> queue;
    CtWaylandMsg motion = makeMessage(CtWaylandMsgType::kMotion, 100u);
    motion.x = 7;
    motion.y = 8;

    source.enqueueNativeMessage(motion); // inactive: goes to pending buffer
    EXPECT_EQ(source.pendingCountForTest(), 1u);
    EXPECT_TRUE(source.activate());
    EXPECT_EQ(source.pendingCountForTest(), 1u); // activate must NOT clear it

    source.injectMessageForTest(queue, makeConfigure(1u, 640, 480, false),
                                CtSize{640, 480});
    source.pollWithoutPumpForTest(queue);
    EXPECT_EQ(source.pendingCountForTest(), 0u); // replayed by poll
    EXPECT_EQ(queue.size(), 1u);                 // pending event was delivered
}

TEST_CASE(wayland_source_self_repeat_not_rearmed_by_same_batch_release)
{
    CtWaylandEventSource<CtUiEventSet> source(fakeDisplay(), {});
    source.activate();
    crisp::event::CtQueue<CtUiEventSet> queue;
    const CtSize size{100, 100};
    source.injectMessageForTest(queue, makeConfigure(1u, 100, 100, false),
                                size);
    CtWaylandMsg repeatInfo = makeMessage(CtWaylandMsgType::kRepeatInfo);
    repeatInfo.state = 100u; // rate
    repeatInfo.x = 1;        // delay (ms)
    source.injectMessageForTest(queue, repeatInfo, size);

    CtWaylandMsg press = makeMessage(CtWaylandMsgType::kKeyPress, 200u);
    press.keySym = 0x41u;
    source.enqueueNativeMessage(press);
    source.pollWithoutPumpForTest(queue); // first press arms the timer
    EXPECT_EQ(source.activeRepeatCountForTest(), 1u);
    EXPECT_TRUE(source.computeAutoRepeatForTest(0x41u, true)); // compositor repeat

    CtWaylandMsg release = makeMessage(CtWaylandMsgType::kKeyRelease, 201u);
    release.keySym = 0x41u;
    source.enqueueNativeMessage(release);
    const std::size_t before = queue.size();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    source.pollWithoutPumpForTest(queue);

    // Only the release is delivered: no spurious repeat press after it.
    EXPECT_EQ(queue.size(), before + 1u);
    EXPECT_EQ(source.activeRepeatCountForTest(), 0u);
}

TEST_CASE(wayland_source_hot_path_zero_allocation)
{
    CtWaylandEventSource<CtUiEventSet> source(fakeDisplay(), {});
    source.activate();
    crisp::event::CtQueue<CtUiEventSet> queue;
    source.injectMessageForTest(queue, makeConfigure(1u, 640, 480, false),
                                CtSize{640, 480});
    CtWaylandMsg motion = makeMessage(CtWaylandMsgType::kMotion, 42u);
    motion.x = 10;
    motion.y = 20;

    crisp::test::CtScopedAllocCounting counting;
    source.enqueueNativeMessage(motion); // callback -> fixed-capacity ring
    CtMousePayload mouse{};
    CtKeyPayload key{};
    EXPECT_TRUE(source.prepareNextPayloadForTest(&mouse, &key)); // drain+map
    EXPECT_EQ(counting.count(), static_cast<std::size_t>(0));
}
