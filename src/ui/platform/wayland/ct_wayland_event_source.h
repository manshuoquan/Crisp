#pragma once

// ct_wayland_event_source.h - W-UI3 polling source for Wayland.
// No libwayland/xkbcommon type appears in this header or the .inl implementation.
// Native listeners are attached only in the guarded .cpp; display arrives as
// a separate constructor argument and is never stored in CtWaylandBindings.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "../../../event/ct_event_source.h"
#include "../../../event/ct_queue.h"
#include "../../../event/ct_receiver.h"
#include "../../../event/ct_type_key.h"
#include "../../ct_input_mapper.h"
#include "ct_wayland_mapper.h"
#include "ct_wayland_types.h"

namespace crisp::ui {

/// Portable callback bundle used by native listeners in the implementation TU.
struct CtWaylandNativeCallbacks final {
    void* m_data = nullptr;
    void (*m_onMessage)(void* data,
                        const wayland::CtWaylandMsg& msg) noexcept = nullptr;
    void (*m_onModifiers)(void* data, std::uint32_t modifiers) noexcept =
        nullptr;
};

/// Borrow wl_pointer/wl_keyboard objects from an owned wl_seat.
bool acquireWaylandInputObjects(void* seat, void** pointer,
                                void** keyboard) noexcept;

/// Release borrowed pointer/keyboard proxies before the seat is destroyed.
void releaseWaylandInputObjects(void* pointer, void* keyboard) noexcept;

/// Attach seat/pointer/keyboard listeners with opaque native state in `outState`.
bool attachWaylandInputListeners(
    void* source, const wayland::CtWaylandBindings& bindings,
    const CtWaylandNativeCallbacks& callbacks, void** outState) noexcept;

/// Destroy xkb context/keymap/state owned by the native listener state.
void destroyWaylandInputState(void* nativeState) noexcept;

/// Flush, 0ms poll, dispatch pending/readable events, flush again. Returns
/// false on POLLERR/POLLHUP so the portable source can deactivate.
bool pumpWaylandDisplay(void* display) noexcept;

/// Wayland polling source. All native objects are BORROWED from the owning
/// CtPlatformWindowWayland, which deactivates and detaches this source before
/// destroying them. UI-thread only; callbacks write fixed-capacity storage.
template <typename EventSet>
class CtWaylandEventSource final : public crisp::event::CtEventSource {
public:
    CtWaylandEventSource(
        void* display, const wayland::CtWaylandBindings& bindings) noexcept;
    ~CtWaylandEventSource() override;

    void poll(crisp::event::CtQueueBase& queue) override;
    bool activate() override;
    void deactivate() noexcept override;
    std::string_view sourceName() const noexcept override;
    bool needsPollingWakeup() const noexcept override { return true; }

    /// True after xdg_toplevel.close was observed.
    bool closeRequested() const noexcept { return m_closeRequested; }

    /// True after xdg_toplevel.configure reported the activated state.
    bool isActive() const noexcept { return m_activated; }

    /// Attach seat/pointer/keyboard listeners using the bindings supplied at
    /// construction. Setup path (UI thread); returns false in logic-only
    /// builds. The owning window calls this once after native objects exist.
    bool attachNativeListeners() noexcept;

    /// Native callback entry. UI thread only; writes ring/pending storage.
    void enqueueNativeMessage(const wayland::CtWaylandMsg& msg) noexcept;

    /// Native keyboard callback stores effective modifiers for later mapping.
    void setRawModifiersForNative(std::uint32_t modifiers) noexcept {
        m_rawModifiers.bits = static_cast<crisp::input::CtModifiers::mask_type>(
            modifiers);
    }

    /// Thunks passed to native listener attachment helpers.
    static void nativeMessageThunk(void* data,
                                   const wayland::CtWaylandMsg& msg) noexcept;
    static void nativeModifiersThunk(void* data,
                                     std::uint32_t modifiers) noexcept;

    /// Window-side handler invoked by poll() after an xdg configure message.
    void setConfigureHandler(void* data,
                             void (*handler)(void* data, std::uint32_t serial,
                                             int width, int height)) noexcept;

    /// Test-only: run the portable poll sequence without touching the native
    /// display (safe with a synthetic display pointer in native builds).
    void pollWithoutPumpForTest(crisp::event::CtQueueBase& queue);
    std::size_t pendingCountForTest() const noexcept;

    /// Test-only deterministic anchor injection.
    void setTimeAnchorForTest(std::chrono::steady_clock::time_point steady,
                              std::uint32_t platformMs) noexcept;
    std::uint32_t epochForTest() const noexcept { return m_anchor.m_epoch; }
    std::uint32_t lastPlatformMsForTest() const noexcept {
        return m_anchor.m_lastPlatformMs;
    }
    bool isAnchoredForTest() const noexcept { return m_anchor.m_anchored; }
    bool computeAutoRepeatForTest(std::uint32_t keySym, bool pressed) noexcept;
    void injectMessageForTest(crisp::event::CtQueueBase& queue,
                              const wayland::CtWaylandMsg& msg,
                              const CtSize& size);
    void fireDueRepeatsForTest();
    bool prepareNextPayloadForTest(crisp::input::CtMousePayload* mouse,
                                   crisp::input::CtKeyPayload* key) noexcept;
    /// Force the current axis sequence to appear older than the 1000ms bound.
    void expireAxisSequenceForTest() noexcept;
    std::size_t activeRepeatCountForTest() const noexcept;
    int repeatIntervalForTest() const noexcept;
    std::size_t ringDroppedForTest() const noexcept;
    std::size_t activationDroppedForTest() const noexcept;

private:
    static constexpr std::size_t kPendingCapacity = 8u;
    static constexpr std::size_t kPressedCapacity = 32u;
    static constexpr std::size_t kRepeatCapacity = 32u;
    static constexpr std::chrono::milliseconds kAxisSequenceTimeout{1000};

    struct CtRepeatSlot final {
        std::uint32_t m_keySym = 0;
        std::chrono::steady_clock::time_point m_next{};
        std::uint32_t m_intervalMs = 0;
        bool m_active = false;
    };

    bool isKeyPressed(std::uint32_t keySym) const noexcept;
    bool computeAutoRepeat(std::uint32_t keySym, bool pressed) noexcept;
    void scheduleRepeat(std::uint32_t keySym) noexcept;
    void clearRepeat(std::uint32_t keySym) noexcept;
    void clearRepeats() noexcept;
    void fireDueRepeats() noexcept;
    void applyTimeFilter(const wayland::CtWaylandMsg& msg) noexcept;
    bool advanceAxisSequence(const wayland::CtWaylandMsg& msg) noexcept;
    void clearAxisSequence() noexcept;
    void handleMessage(crisp::event::CtQueueBase& queue,
                       const wayland::CtWaylandMsg& msg,
                       const CtSize& widgetSize);
    void handleConfigure(const wayland::CtWaylandMsg& msg) noexcept;
    void handleRepeatInfo(const wayland::CtWaylandMsg& msg) noexcept;
    void updateHeldButtons(const wayland::CtWaylandMsg& msg) noexcept;
    bool mapKeyMessage(const wayland::CtWaylandMsg& msg,
                       platform::CtInputMapperResult& result,
                       crisp::event::CtQueueBase& queue);
    void pollCore(crisp::event::CtQueueBase& queue, bool pumpNative);

    void* m_display = nullptr;
    wayland::CtWaylandBindings m_bindings{};
    void* m_nativeState = nullptr;
    void* m_configureData = nullptr;
    void (*m_configureHandler)(void*, std::uint32_t, int, int) = nullptr;
    bool m_active = false;
    bool m_closeRequested = false;
    bool m_activated = false;
    crisp::input::CtModifiers m_rawModifiers{};
    crisp::input::CtMouseButtons m_heldButtons{};
    int m_repeatIntervalMs = 0; ///< 1000 / repeat_info rate (rate is per-second)
    int m_repeatDelay = 0;      ///< repeat_info delay in milliseconds
    wayland::CtWaylandMsgRing m_ring{};
    wayland::CtWaylandMsg m_pending[kPendingCapacity]{};
    std::size_t m_pendingCount = 0;
    std::uint32_t m_pressedKeys[kPressedCapacity]{};
    std::size_t m_pressedCount = 0;
    CtRepeatSlot m_repeats[kRepeatCapacity]{};
    wayland::CtWaylandAxisSequence m_axisSequence{};
    platform::CtPlatformTimeAnchor m_anchor{};
    platform::CtDblClickState m_dblClick;
    int m_width = 0;
    int m_height = 0;
    std::size_t m_activationDropped = 0;
};

} // namespace crisp::ui

#include "ct_wayland_event_source.inl"
