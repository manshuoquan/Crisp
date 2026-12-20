#pragma once

// ct_wayland_types.h - portable Wayland value types and connection contract
// (W-UI1). No libwayland/xkbcommon type is exposed through this header.

#include <chrono>
#include <cstddef>
#include <cstdint>

#include "../ct_time_anchor.h"

namespace crisp::ui::wayland {

using CtWaylandTimeAnchor = crisp::ui::platform::CtPlatformTimeAnchor;

/// Normalized Wayland message kinds. No libwayland type is exposed.
enum class CtWaylandMsgType : std::uint8_t {
    kKeyPress = 0, kKeyRelease = 1,
    kButtonPress = 2, kButtonRelease = 3, kMotion = 4,
    kAxis = 5, kAxisValue120 = 6, kAxisStop = 7,
    kFrame = 8,
    kConfigure = 9, kClose = 10, kKeymap = 11, kRepeatInfo = 12,
    kEnter = 13, kLeave = 14, kOther = 255,
};

/// Origin of a wl_pointer axis sequence (v5+).
enum class CtWaylandAxisSource : std::uint8_t {
    kUnknown = 0, kWheel = 1, kFinger = 2,
};

/// Per-axis state of one bounded axis sequence (frame/axis_stop delimited).
struct CtWaylandAxisStep final {
    bool m_legacySeen = false;
    bool m_value120Seen = false;
    std::chrono::steady_clock::time_point m_lastTime{};
};

/// Whole pointer axis sequence; index 0 = horizontal, 1 = vertical.
struct CtWaylandAxisSequence final {
    CtWaylandAxisStep m_axes[2]{};
    bool m_frameBoundary = false;
    std::chrono::steady_clock::time_point m_started{};
};

/// Borrowed object bundle supplied by the owning window before callbacks are
/// registered. Every pointer is BORROWED; the window outlives the source.
/// NOTE: the wl_display* is NOT part of this bundle; it is passed as a separate
/// constructor argument to CtWaylandEventSource.
struct CtWaylandBindings final {
    void* m_seat = nullptr;
    void* m_pointer = nullptr;
    void* m_keyboard = nullptr;
    void* m_xdgSurface = nullptr;
    void* m_xdgToplevel = nullptr;
};

/// Pure value-semantic message carrier written by libwayland callbacks.
/// All fixed-point values are converted to integers in the native TU.
struct CtWaylandMsg final {
    CtWaylandMsgType type = CtWaylandMsgType::kOther;
    std::uint32_t time = 0;
    int x = 0;
    int y = 0;
    std::uint32_t state = 0;
    std::uint32_t keySym = 0;
    std::uint32_t keyCode = 0;
    std::uint32_t button = 0;
    std::int32_t axisValue = 0;
    std::int32_t axisValue120 = 0;
    CtWaylandAxisSource axisSource = CtWaylandAxisSource::kUnknown;
    std::uint8_t axis = 0;
    std::uint32_t serial = 0;
    bool isSelfRepeat = false; ///< injected by the source timer, not the compositor
};

/// Fixed-capacity ring written by callbacks and drained by poll().
/// Overflow increments m_dropped; it never grows or allocates. clear()
/// resets queue positions only; m_dropped is retained for caller reporting.
struct CtWaylandMsgRing final {
    static constexpr std::size_t kCapacity = 256;
    void push(const CtWaylandMsg& msg) noexcept;
    bool pop(CtWaylandMsg* out) noexcept;
    void clear() noexcept;
    CtWaylandMsg m_ring[kCapacity]{};
    std::size_t m_head = 0;
    std::size_t m_tail = 0;
    std::size_t m_dropped = 0;
};

/// Owned connection result of connectWayland(). The display pointer and the
/// bound globals are released by disconnectWayland().
struct CtWaylandConnection final {
    void* m_display = nullptr;      ///< owned wl_display*
    void* m_compositor = nullptr;   ///< owned wl_compositor*
    void* m_seat = nullptr;         ///< owned wl_seat*
    void* m_xdgWmBase = nullptr;    ///< owned xdg_wm_base* (W-UI2)
};

/// Connect to the default compositor and bind globals through the wl_registry
/// listener. Only wl_compositor is required; wl_seat is optional (headless
/// compositors may omit it and input degrades in initializeEventSource()).
/// xdg_wm_base is validated at the window layer. Returns false only when the
/// compositor is missing; no partial connection is left behind. Allocation is
/// allowed and the roundtrip may block: setup path, never a hot path.
bool connectWayland(CtWaylandConnection* out) noexcept;

/// Bind core globals on an EXTERNALLY owned wl_display without connecting a
/// new one (docs/ui/17 D11 RHI6 same-display constraint). The caller owns
/// `display` and must keep it alive until releaseWaylandGlobals() returns;
/// this function never calls wl_display_disconnect(). Used by secondary
/// present-test windows that share one display with the primary window.
bool connectWaylandOn(void* display, CtWaylandConnection* out) noexcept;

/// Destroy bound globals ONLY; leave the (externally owned) display connected.
/// Pair with connectWaylandOn(). Safe on a partial connection.
void releaseWaylandGlobals(CtWaylandConnection& connection) noexcept;

/// Destroy bound globals and disconnect the display. Safe on a partial
/// connection; leaves the object empty.
void disconnectWayland(CtWaylandConnection& connection) noexcept;

} // namespace crisp::ui::wayland
