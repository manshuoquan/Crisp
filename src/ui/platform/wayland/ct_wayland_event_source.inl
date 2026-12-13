// ct_wayland_event_source.inl - portable W-UI3 source template.
// Contains NO libwayland/xkbcommon header; native calls stay in the .cpp.
// The same definitions compile into crisp_ui (native) and logic-only tests.

#include <cassert>
#include <type_traits>
#include <utility>
#include <variant>

namespace crisp::ui {
namespace {

template <typename EventSet>
void pushWaylandInput(crisp::event::CtQueueBase& queue,
                      const platform::CtInputMapperResult& result) {
    std::visit(
        [&queue](const auto& payload) {
            using T = std::decay_t<decltype(payload)>;
            if constexpr (std::is_same_v<T, std::monostate>) {
                (void)queue;
            } else {
                assert(queue.eventSetId() ==
                       crisp::event::CtTypeKey<EventSet>::value());
                const std::weak_ptr<crisp::event::CtReceiver> broadcast{};
                auto& concrete = static_cast<crisp::event::CtQueue<EventSet>&>(
                    queue);
                concrete.push(broadcast,
                              crisp::event::CtEvent<T>(
                                  crisp::event::CtEventOrigin::kSystem,
                                  payload));
            }
        },
        result);
}

std::uint8_t waylandButtonMask(std::uint32_t code) noexcept {
    switch (code) {
    case 0x110: return crisp::input::CtMouseButtons::kPrimary;
    case 0x111: return crisp::input::CtMouseButtons::kSecondary;
    case 0x112: return crisp::input::CtMouseButtons::kMiddle;
    case 0x113: return crisp::input::CtMouseButtons::kX1;
    case 0x114: return crisp::input::CtMouseButtons::kX2;
    default:    return crisp::input::CtMouseButtons::kNone;
    }
}

} // namespace

template <typename EventSet>
CtWaylandEventSource<EventSet>::CtWaylandEventSource(
    void* display, const wayland::CtWaylandBindings& bindings) noexcept
    : m_display(display), m_bindings(bindings) {}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::nativeMessageThunk(
    void* data, const wayland::CtWaylandMsg& msg) noexcept {
    auto* self = static_cast<CtWaylandEventSource<EventSet>*>(data);
    if (self != nullptr)
        self->enqueueNativeMessage(msg);
}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::nativeModifiersThunk(
    void* data, std::uint32_t modifiers) noexcept {
    auto* self = static_cast<CtWaylandEventSource<EventSet>*>(data);
    if (self != nullptr)
        self->setRawModifiersForNative(modifiers);
}

template <typename EventSet>
CtWaylandEventSource<EventSet>::~CtWaylandEventSource() {
    destroyWaylandInputState(m_nativeState);
    m_nativeState = nullptr;
    // Borrowed proxies are released here, before the owning window destroys
    // the seat. Both calls are no-ops in logic-only builds (null handles).
    releaseWaylandInputObjects(m_bindings.m_pointer, m_bindings.m_keyboard);
    m_bindings.m_pointer = nullptr;
    m_bindings.m_keyboard = nullptr;
}

template <typename EventSet>
bool CtWaylandEventSource<EventSet>::attachNativeListeners() noexcept {
    CtWaylandNativeCallbacks callbacks{};
    callbacks.m_data = this;
    callbacks.m_onMessage =
        &CtWaylandEventSource<EventSet>::nativeMessageThunk;
    callbacks.m_onModifiers =
        &CtWaylandEventSource<EventSet>::nativeModifiersThunk;
    return attachWaylandInputListeners(this, m_bindings, callbacks,
                                       &m_nativeState);
}

template <typename EventSet>
bool CtWaylandEventSource<EventSet>::activate() {
    if (m_active)
        return true;
    if (m_display == nullptr)
        return false;
    // Do NOT clear pending/drop state here: messages that arrived before
    // activation must be replayed by the next poll() (D8 step 3).
    m_active = true;
    return true;
}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::deactivate() noexcept {
    m_active = false;
}

template <typename EventSet>
std::string_view CtWaylandEventSource<EventSet>::sourceName() const noexcept {
    return "CtWaylandEventSource";
}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::enqueueNativeMessage(
    const wayland::CtWaylandMsg& msg) noexcept {
    if (m_active) {
        m_ring.push(msg);
        return;
    }
    if (m_pendingCount < kPendingCapacity)
        m_pending[m_pendingCount++] = msg;
    else
        ++m_activationDropped;
}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::setConfigureHandler(
    void* data,
    void (*handler)(void*, std::uint32_t, int, int)) noexcept {
    m_configureData = data;
    m_configureHandler = handler;
}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::setTimeAnchorForTest(
    std::chrono::steady_clock::time_point steady,
    std::uint32_t platformMs) noexcept {
    platform::setTimeAnchorForTest(m_anchor, steady, platformMs);
}

template <typename EventSet>
bool CtWaylandEventSource<EventSet>::computeAutoRepeatForTest(
    std::uint32_t keySym, bool pressed) noexcept {
    return computeAutoRepeat(keySym, pressed);
}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::injectMessageForTest(
    crisp::event::CtQueueBase& queue, const wayland::CtWaylandMsg& msg,
    const CtSize& size) {
    handleMessage(queue, msg, size);
}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::fireDueRepeatsForTest() {
    fireDueRepeats();
}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::expireAxisSequenceForTest() noexcept {
    const auto stale =
        std::chrono::steady_clock::now() - 2 * kAxisSequenceTimeout;
    m_axisSequence.m_started = stale;
    for (wayland::CtWaylandAxisStep& step : m_axisSequence.m_axes)
        step.m_lastTime = stale;
}

template <typename EventSet>
int CtWaylandEventSource<EventSet>::repeatIntervalForTest() const noexcept {
    return m_repeatIntervalMs;
}

template <typename EventSet>
std::size_t CtWaylandEventSource<EventSet>::activeRepeatCountForTest()
    const noexcept {
    std::size_t count = 0;
    for (const CtRepeatSlot& slot : m_repeats)
        if (slot.m_active)
            ++count;
    return count;
}

template <typename EventSet>
std::size_t CtWaylandEventSource<EventSet>::ringDroppedForTest() const noexcept {
    return m_ring.m_dropped;
}

template <typename EventSet>
std::size_t CtWaylandEventSource<EventSet>::activationDroppedForTest()
    const noexcept {
    return m_activationDropped;
}

template <typename EventSet>
bool CtWaylandEventSource<EventSet>::isKeyPressed(
    std::uint32_t keySym) const noexcept {
    for (std::size_t i = 0; i < m_pressedCount; ++i)
        if (m_pressedKeys[i] == keySym)
            return true;
    return false;
}

template <typename EventSet>
bool CtWaylandEventSource<EventSet>::computeAutoRepeat(std::uint32_t keySym,
                                                       bool pressed) noexcept {
    if (!pressed) {
        for (std::size_t i = 0; i < m_pressedCount; ++i) {
            if (m_pressedKeys[i] != keySym)
                continue;
            for (std::size_t j = i + 1; j < m_pressedCount; ++j)
                m_pressedKeys[j - 1] = m_pressedKeys[j];
            --m_pressedCount;
            break;
        }
        clearRepeat(keySym);
        return false;
    }
    for (std::size_t i = 0; i < m_pressedCount; ++i)
        if (m_pressedKeys[i] == keySym)
            return true;
    if (m_pressedCount < kPressedCapacity)
        m_pressedKeys[m_pressedCount++] = keySym;
    if (m_repeatIntervalMs > 0 && m_repeatDelay > 0)
        scheduleRepeat(keySym);
    return false;
}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::scheduleRepeat(
    std::uint32_t keySym) noexcept {
    for (std::size_t i = 0; i < kRepeatCapacity; ++i) {
        if (m_repeats[i].m_active && m_repeats[i].m_keySym == keySym)
            return;
    }
    for (std::size_t i = 0; i < kRepeatCapacity; ++i) {
        if (m_repeats[i].m_active)
            continue;
        m_repeats[i].m_keySym = keySym;
        m_repeats[i].m_next =
            std::chrono::steady_clock::now() +
            std::chrono::milliseconds(static_cast<int>(m_repeatDelay));
        m_repeats[i].m_intervalMs =
            static_cast<std::uint32_t>(m_repeatIntervalMs);
        m_repeats[i].m_active = true;
        return;
    }
}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::clearRepeat(
    std::uint32_t keySym) noexcept {
    for (std::size_t i = 0; i < kRepeatCapacity; ++i) {
        if (m_repeats[i].m_active && m_repeats[i].m_keySym == keySym)
            m_repeats[i].m_active = false;
    }
}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::clearRepeats() noexcept {
    for (CtRepeatSlot& slot : m_repeats)
        slot.m_active = false;
}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::fireDueRepeats() noexcept {
    const auto now = std::chrono::steady_clock::now();
    for (CtRepeatSlot& slot : m_repeats) {
        if (!slot.m_active || slot.m_next > now || slot.m_intervalMs == 0)
            continue;
        wayland::CtWaylandMsg msg;
        msg.type = wayland::CtWaylandMsgType::kKeyPress;
        msg.time = m_anchor.m_lastPlatformMs;
        msg.keySym = slot.m_keySym;
        msg.state = m_rawModifiers.bits;
        msg.isSelfRepeat = true;
        m_ring.push(msg);
        slot.m_next +=
            std::chrono::milliseconds(static_cast<int>(slot.m_intervalMs));
    }
}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::applyTimeFilter(
    const wayland::CtWaylandMsg& msg) noexcept {
    using wayland::CtWaylandMsgType;
    // Only messages that actually carry a compositor timestamp enter the
    // anchor. In particular frame/enter/leave/axis_value120 have NO time
    // argument in the protocol; treating their default 0 as a real timestamp
    // would fabricate a 2^32 wrap whenever lastPlatformMs is in the upper half.
    if (msg.type == CtWaylandMsgType::kConfigure ||
        msg.type == CtWaylandMsgType::kClose ||
        msg.type == CtWaylandMsgType::kKeymap ||
        msg.type == CtWaylandMsgType::kRepeatInfo ||
        msg.type == CtWaylandMsgType::kOther ||
        msg.type == CtWaylandMsgType::kFrame ||
        msg.type == CtWaylandMsgType::kEnter ||
        msg.type == CtWaylandMsgType::kLeave ||
        msg.type == CtWaylandMsgType::kAxisValue120)
        return;
    platform::notePlatformTime(m_anchor, msg.time);
}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::clearAxisSequence() noexcept {
    m_axisSequence = wayland::CtWaylandAxisSequence{};
}

template <typename EventSet>
bool CtWaylandEventSource<EventSet>::advanceAxisSequence(
    const wayland::CtWaylandMsg& msg) noexcept {
    using wayland::CtWaylandMsgType;
    if (msg.type == CtWaylandMsgType::kFrame) {
        clearAxisSequence();
        return false;
    }
    if (msg.type == CtWaylandMsgType::kAxisStop) {
        // Both frame and axis_stop end the bounded sequence (D7).
        clearAxisSequence();
        return false;
    }
    if (msg.type != CtWaylandMsgType::kAxis &&
        msg.type != CtWaylandMsgType::kAxisValue120)
        return true;
    if (msg.axis >= 2)
        return false;
    const auto now = std::chrono::steady_clock::now();
    // Timeout is measured from the LAST event on this axis, not from the
    // sequence start, so a long continuous scroll is one sequence (D7).
    const auto& last = m_axisSequence.m_axes[msg.axis].m_lastTime;
    if (last.time_since_epoch().count() != 0 &&
        now - last > kAxisSequenceTimeout)
        clearAxisSequence();
    if (m_axisSequence.m_started.time_since_epoch().count() == 0)
        m_axisSequence.m_started = now;
    auto& step = m_axisSequence.m_axes[msg.axis];
    const bool value120 = msg.type == CtWaylandMsgType::kAxisValue120;
    if ((value120 && step.m_legacySeen) ||
        (!value120 && step.m_value120Seen))
        return false;
    if (value120)
        step.m_value120Seen = true;
    else
        step.m_legacySeen = true;
    step.m_lastTime = now;
    m_axisSequence.m_frameBoundary = true;
    return true;
}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::handleConfigure(
    const wayland::CtWaylandMsg& msg) noexcept {
    if (msg.x > 0)
        m_width = msg.x;
    if (msg.y > 0)
        m_height = msg.y;
    // Activation is inbound and authoritative on every configure.
    m_activated = (msg.state & 1u) != 0;
    if (msg.serial != 0 && m_configureHandler != nullptr)
        m_configureHandler(m_configureData, msg.serial, msg.x, msg.y);
}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::handleRepeatInfo(
    const wayland::CtWaylandMsg& msg) noexcept {
    // Wayland repeat_info(rate, delay): rate is repeats per SECOND, delay is
    // milliseconds; convert rate to an interval before scheduling timers.
    const int rate = static_cast<int>(msg.state);
    const int delay = static_cast<int>(msg.x);
    m_repeatIntervalMs = rate > 0 ? (1000 / rate > 0 ? 1000 / rate : 1) : 0;
    m_repeatDelay = delay > 0 ? delay : 0;
    if (m_repeatIntervalMs <= 0 || m_repeatDelay <= 0)
        clearRepeats();
}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::updateHeldButtons(
    const wayland::CtWaylandMsg& msg) noexcept {
    const std::uint8_t mask = waylandButtonMask(msg.button);
    if (msg.type == wayland::CtWaylandMsgType::kButtonPress)
        m_heldButtons.bits =
            static_cast<std::uint8_t>(m_heldButtons.bits | mask);
    else if (msg.type == wayland::CtWaylandMsgType::kButtonRelease)
        m_heldButtons.bits =
            static_cast<std::uint8_t>(m_heldButtons.bits & ~mask);
}

template <typename EventSet>
bool CtWaylandEventSource<EventSet>::mapKeyMessage(
    const wayland::CtWaylandMsg& msg, platform::CtInputMapperResult& result,
    crisp::event::CtQueueBase& queue) {
    bool repeat = false;
    if (msg.isSelfRepeat) {
        // Self repeat never re-arms a timer and is dropped after a release.
        if (!isKeyPressed(msg.keySym))
            return false;
        repeat = true;
    } else {
        repeat = computeAutoRepeat(
            msg.keySym, msg.type == wayland::CtWaylandMsgType::kKeyPress);
    }
    result = wayland::mapWaylandKey(msg, repeat, m_rawModifiers);
    // Unknown keysyms map to monostate (or kUnknown): both are real losses.
    const bool mapped =
        std::holds_alternative<crisp::input::CtKeyPayload>(result) &&
        std::get<crisp::input::CtKeyPayload>(result).key !=
            crisp::input::CtKeyButton::kUnknown;
    if (!mapped) {
        queue.recordAsyncDrop(
            crisp::event::CtTypeKey<crisp::input::CtKeyPayload>::value());
    }
    return true;
}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::handleMessage(
    crisp::event::CtQueueBase& queue, const wayland::CtWaylandMsg& msg,
    const CtSize& widgetSize) {
    using wayland::CtWaylandMsgType;
    applyTimeFilter(msg);

    switch (msg.type) {
    case CtWaylandMsgType::kConfigure:
        handleConfigure(msg);
        return;
    case CtWaylandMsgType::kClose:
        m_closeRequested = true;
        return;
    case CtWaylandMsgType::kRepeatInfo:
        handleRepeatInfo(msg);
        return;
    case CtWaylandMsgType::kFrame:
    case CtWaylandMsgType::kAxisStop:
        // Boundary messages carry no payload but MUST advance the sequence.
        (void)advanceAxisSequence(msg);
        return;
    case CtWaylandMsgType::kEnter:
    case CtWaylandMsgType::kLeave:
    case CtWaylandMsgType::kKeymap:
    case CtWaylandMsgType::kOther:
        return;
    default:
        break;
    }

    updateHeldButtons(msg);
    platform::CtInputMapperResult result{std::monostate{}};
    if (msg.type == CtWaylandMsgType::kKeyPress ||
        msg.type == CtWaylandMsgType::kKeyRelease) {
        if (!mapKeyMessage(msg, result, queue))
            return;
    } else if (advanceAxisSequence(msg)) {
        result = wayland::mapWaylandMouse(msg, widgetSize, m_dblClick,
                                          m_anchor, m_heldButtons);
    }
    pushWaylandInput<EventSet>(queue, result);
}

template <typename EventSet>
bool CtWaylandEventSource<EventSet>::prepareNextPayloadForTest(
    crisp::input::CtMousePayload* mouse,
    crisp::input::CtKeyPayload* key) noexcept {
    wayland::CtWaylandMsg msg;
    if (!m_ring.pop(&msg))
        return false;
    applyTimeFilter(msg);
    if (msg.type == wayland::CtWaylandMsgType::kFrame ||
        msg.type == wayland::CtWaylandMsgType::kAxisStop) {
        (void)advanceAxisSequence(msg);
        return false;
    }
    if (!advanceAxisSequence(msg))
        return false;
    const CtSize size{m_width, m_height};
    const platform::CtInputMapperResult result =
        (msg.type == wayland::CtWaylandMsgType::kKeyPress ||
         msg.type == wayland::CtWaylandMsgType::kKeyRelease)
            ? wayland::mapWaylandKey(msg, false, m_rawModifiers)
            : wayland::mapWaylandMouse(msg, size, m_dblClick, m_anchor,
                                       m_heldButtons);
    if (mouse != nullptr && std::holds_alternative<crisp::input::CtMousePayload>(
                                result))
        *mouse = std::get<crisp::input::CtMousePayload>(result);
    if (key != nullptr &&
        std::holds_alternative<crisp::input::CtKeyPayload>(result))
        *key = std::get<crisp::input::CtKeyPayload>(result);
    return true;
}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::poll(
    crisp::event::CtQueueBase& queue) {
    pollCore(queue, true);
}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::pollWithoutPumpForTest(
    crisp::event::CtQueueBase& queue) {
    pollCore(queue, false);
}

template <typename EventSet>
std::size_t CtWaylandEventSource<EventSet>::pendingCountForTest()
    const noexcept {
    return m_pendingCount;
}

template <typename EventSet>
void CtWaylandEventSource<EventSet>::pollCore(
    crisp::event::CtQueueBase& queue, bool pumpNative) {
    if (!m_active || (pumpNative && m_display == nullptr))
        return;
    if (queue.eventSetId() != crisp::event::CtTypeKey<EventSet>::value()) {
        assert(false && "CtWaylandEventSource polled against a different EventSet");
        return;
    }
    const std::uint64_t eventSetKey =
        crisp::event::CtTypeKey<EventSet>::value();
    if (m_activationDropped != 0) {
        queue.recordAsyncDrop(eventSetKey);
        m_activationDropped = 0;
    }
    if (m_ring.m_dropped != 0) {
        queue.recordAsyncDrop(eventSetKey);
        m_ring.m_dropped = 0;
    }
    const CtSize widgetSize{m_width, m_height};
    for (std::size_t i = 0; i < m_pendingCount; ++i)
        handleMessage(queue, m_pending[i], widgetSize);
    m_pendingCount = 0;
    // Self repeats are injected BEFORE the compositor batch so a same-batch
    // release is processed after the repeat (D6: never re-arm on a repeat).
    fireDueRepeats();
    if (pumpNative && !pumpWaylandDisplay(m_display)) {
        deactivate();
        queue.recordAsyncDrop(eventSetKey);
    }
    wayland::CtWaylandMsg msg;
    while (m_ring.pop(&msg))
        handleMessage(queue, msg, widgetSize);
}

} // namespace crisp::ui
