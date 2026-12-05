// ct_x11_event_source.inl - template implementation (B-UI1).
// Contains NO Xlib header; native calls are isolated in the .cpp helpers.

#ifdef CRISP_UI_X11

#include <cassert>
#include <utility>
#include <variant>

namespace crisp::ui {

template <typename EventSet>
CtX11EventSource<EventSet>::CtX11EventSource(
    void* display, std::uintptr_t window) noexcept
    : m_display(display), m_window(window) {}

template <typename EventSet>
bool CtX11EventSource<EventSet>::activate() {
    if (m_active)
        return true;
    if (m_display == nullptr || m_window == 0)
        return false;
    m_pendingCount = 0;
    m_activationDropped = 0;
    if (!x11::x11AcquireTimeAnchor(m_display, m_window, &m_anchor,
                                   m_pending, kPendingCapacity,
                                   &m_pendingCount, &m_activationDropped))
        return false;
    (void)x11::x11GetWindowSize(m_display, m_window, &m_width, &m_height);
    m_closeRequested = false;
    m_active = true;
    return true;
}

template <typename EventSet>
void CtX11EventSource<EventSet>::deactivate() noexcept {
    m_active = false;
}

template <typename EventSet>
std::string_view CtX11EventSource<EventSet>::sourceName() const noexcept {
    return "CtX11EventSource";
}

template <typename EventSet>
void CtX11EventSource<EventSet>::setTimeAnchorForTest(
    std::chrono::steady_clock::time_point steady,
    std::uint32_t serverMs) noexcept {
    m_anchor.m_steady = steady;
    m_anchor.m_serverMs = serverMs;
    m_anchor.m_lastServerMs = serverMs;
}

template <typename EventSet>
bool CtX11EventSource<EventSet>::computeAutoRepeatForTest(
    std::uint32_t keySym, bool pressed) noexcept {
    return computeAutoRepeat(keySym, pressed);
}

template <typename EventSet>
void CtX11EventSource<EventSet>::injectMessageForTest(
    crisp::event::CtQueueBase& queue, const x11::CtX11Msg& msg,
    const crisp::ui::CtSize& size) {
    handleMessage(queue, msg, size);
}

template <typename EventSet>
std::size_t CtX11EventSource<EventSet>::activationDroppedForTest()
    const noexcept {
    return m_activationDropped;
}

template <typename EventSet>
bool CtX11EventSource<EventSet>::computeAutoRepeat(std::uint32_t keySym,
                                                   bool pressed) noexcept {
    if (!pressed) {
        for (std::size_t i = 0; i < m_pressedCount; ++i) {
            if (m_pressedKeys[i] == keySym) {
                for (std::size_t j = i + 1; j < m_pressedCount; ++j)
                    m_pressedKeys[j - 1] = m_pressedKeys[j];
                --m_pressedCount;
                break;
            }
        }
        return false;
    }
    for (std::size_t i = 0; i < m_pressedCount; ++i)
        if (m_pressedKeys[i] == keySym)
            return true;
    if (m_pressedCount < kPressedCapacity)
        m_pressedKeys[m_pressedCount++] = keySym;
    return false;
}

template <typename EventSet>
void CtX11EventSource<EventSet>::handleMessage(
    crisp::event::CtQueueBase& queue, const x11::CtX11Msg& msg,
    const crisp::ui::CtSize& widgetSize) {
    using crisp::event::CtEvent;
    using crisp::event::CtEventOrigin;
    using crisp::event::CtReceiver;
    using crisp::event::CtQueue;
    using crisp::event::CtTypeKey;
    using crisp::input::CtKeyPayload;
    using crisp::input::CtMousePayload;

    // ConfigureNotify/Other carry no server time. Time==0 is a LEGAL X server
    // value after a 32-bit wrap, so it must NOT skip wrap detection.
    if (msg.type != x11::CtX11MsgType::kConfigureNotify &&
        msg.type != x11::CtX11MsgType::kDeleteRequest &&
        msg.type != x11::CtX11MsgType::kOther) {
        // True low-32-bit wrap: the time moved backwards by more than half
        // the 32-bit range. The old "time + 2^31 < last" test also fired for
        // monotonically increasing times in the upper half of the range.
        if (msg.time < m_anchor.m_lastServerMs &&
            (m_anchor.m_lastServerMs - msg.time) > 0x8000'0000u)
            ++m_anchor.m_epoch;
        m_anchor.m_lastServerMs = msg.time;
    }

    auto& concrete = static_cast<CtQueue<EventSet>&>(queue);
    const std::weak_ptr<CtReceiver> broadcast{}; // empty weak_ptr = broadcast

    if (msg.type == x11::CtX11MsgType::kDeleteRequest) {
        m_closeRequested = true;
        return;
    }
    if (msg.type == x11::CtX11MsgType::kKeyPress ||
        msg.type == x11::CtX11MsgType::kKeyRelease) {
        const bool repeat =
            computeAutoRepeat(msg.keySym,
                              msg.type == x11::CtX11MsgType::kKeyPress);
        platform::CtInputMapperResult result = x11::mapX11Key(msg, repeat);
        if (!platform::isInput(result))
            return;
        CtKeyPayload payload = std::get<CtKeyPayload>(result);
        if (payload.key == crisp::input::CtKeyButton::kUnknown)
            queue.recordAsyncDrop(CtTypeKey<CtKeyPayload>::value());
        concrete.push(broadcast,
                      CtEvent<CtKeyPayload>(CtEventOrigin::kSystem,
                                            std::move(payload)));
        return;
    }
    if (msg.type == x11::CtX11MsgType::kConfigureNotify) {
        m_width = msg.x;
        m_height = msg.y;
        return;
    }
    if (msg.type == x11::CtX11MsgType::kPropertyNotify ||
        msg.type == x11::CtX11MsgType::kOther) {
        return;
    }
    platform::CtInputMapperResult result =
        x11::mapX11Mouse(msg, widgetSize, m_dblClick, m_anchor);
    if (!platform::isInput(result))
        return;
    CtMousePayload payload = std::get<CtMousePayload>(result);
    concrete.push(broadcast,
                  CtEvent<CtMousePayload>(CtEventOrigin::kSystem,
                                          std::move(payload)));
}

template <typename EventSet>
void CtX11EventSource<EventSet>::poll(
    crisp::event::CtQueueBase& queue) {
    if (!m_active || m_display == nullptr || m_window == 0)
        return;
    if (queue.eventSetId() != crisp::event::CtTypeKey<EventSet>::value()) {
        assert(false && "CtX11EventSource polled against a different EventSet");
        return;
    }

    if (m_activationDropped != 0) {
        queue.recordAsyncDrop(
            crisp::event::CtTypeKey<EventSet>::value());
        m_activationDropped = 0;
    }
    const crisp::ui::CtSize widgetSize{m_width, m_height};

    for (std::size_t i = 0; i < m_pendingCount; ++i)
        handleMessage(queue, m_pending[i], widgetSize);
    m_pendingCount = 0;

    x11::CtX11Msg msg;
    while (x11::x11NextMessage(m_display, m_window, &msg))
        handleMessage(queue, msg, widgetSize);
}

} // namespace crisp::ui

#endif // CRISP_UI_X11
