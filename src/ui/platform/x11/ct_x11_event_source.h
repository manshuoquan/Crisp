#pragma once

// ct_x11_event_source.h - X11 message pump AS a CtEventSource (B-UI1).
// EventSet TEMPLATE per MUST-2: the source has a strong-typed injection
// channel into CtEventLoop. No Xlib type appears in this header.

#ifdef CRISP_UI_X11

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "../../../event/ct_event_source.h"
#include "../../../event/ct_queue.h"
#include "../../../event/ct_receiver.h"
#include "../../../event/ct_type_key.h"
#include "../../ct_input_mapper.h"
#include "ct_x11_mapper.h"
#include "ct_x11_types.h"

namespace crisp::ui {

/// X11 polling source. Display/Window are BORROWED: the owning
/// CtPlatformWindowX11 deactivates + detaches this source before destroying
/// them (D11). Fixed-capacity arrays keep the hot path allocation-free.
template <typename EventSet>
class CtX11EventSource final : public crisp::event::CtEventSource {
public:
    CtX11EventSource(void* display, std::uintptr_t window) noexcept;

    void poll(crisp::event::CtQueueBase& queue) override;
    bool activate() override;
    void deactivate() noexcept override;
    std::string_view sourceName() const noexcept override;
    bool needsPollingWakeup() const noexcept override { return true; }

    /// True after a WM_DELETE_WINDOW ClientMessage was observed.
    bool closeRequested() const noexcept { return m_closeRequested; }

    /// Test-only anchor injection: avoids requiring a real X server time
    /// roundtrip in deterministic unit tests.
    void setTimeAnchorForTest(std::chrono::steady_clock::time_point steady,
                              std::uint32_t serverMs) noexcept;
    bool computeAutoRepeatForTest(std::uint32_t keySym,
                                  bool pressed) noexcept;
    void injectMessageForTest(crisp::event::CtQueueBase& queue,
                              const x11::CtX11Msg& msg,
                              const crisp::ui::CtSize& size);
    std::size_t activationDroppedForTest() const noexcept;
    std::uint32_t epochForTest() const noexcept { return m_anchor.m_epoch; }

private:
    static constexpr std::size_t kPendingCapacity = 8;
    static constexpr std::size_t kPressedCapacity = 32;

    bool computeAutoRepeat(std::uint32_t keySym, bool pressed) noexcept;
    void handleMessage(crisp::event::CtQueueBase& queue,
                       const x11::CtX11Msg& msg,
                       const crisp::ui::CtSize& widgetSize);

    void* m_display = nullptr;
    std::uintptr_t m_window = 0;
    bool m_active = false;
    bool m_closeRequested = false;
    x11::CtX11TimeAnchor m_anchor{};
    platform::CtDblClickState m_dblClick;
    x11::CtX11Msg m_pending[kPendingCapacity]{};
    std::size_t m_pendingCount = 0;
    std::uint32_t m_pressedKeys[kPressedCapacity]{};
    std::size_t m_pressedCount = 0;
    int m_width = 0;
    int m_height = 0;
    std::size_t m_activationDropped = 0;
};

} // namespace crisp::ui

#include "ct_x11_event_source.inl"

#endif // CRISP_UI_X11
