#pragma once

// ct_platform_window_wayland.h - native Wayland CtPlatformWindow (W-UI2).
// Every native handle is opaque here; libwayland and wayland-egl headers are
// confined to the implementation TU.

#include <cstddef>
#include <cstdint>
#include <memory>

#include "../../../event/ct_event_source.h"
#include "../../ct_input_mapper.h" // CtUiEventSet
#include "../../ct_platform_window.h"
#include "platform/ct_wayland_window_handle.h"
#include "ct_wayland_event_source.h"
#include "ct_wayland_types.h"
#include "ct_wayland_xdg_shell.h"

namespace crisp::ui {

/// Ordered record of the W-UI2 configure path. The EGL resize entry is
/// recorded even when no EGL window exists yet (the native call is skipped).
enum class CtWaylandWindowOp : std::uint8_t {
    kAckConfigure = 0,
    kEglResize = 1,
    kCommit = 2,
};

/// Fixed-capacity operation log used by window-contract tests.
struct CtWaylandWindowCallLog final {
    static constexpr std::size_t kCapacity = 8u;

    /// Append one operation; overflow is ignored to keep the log bounded.
    void push(CtWaylandWindowOp op) noexcept;

    CtWaylandWindowOp m_ops[kCapacity]{};
    std::size_t m_count = 0;
};

/// Wayland window owner. The connection result is adopted by value; the
/// display is exposed through nativeDisplay() and is never connected twice.
/// This stage owns surface/xdg/EGL and the W-UI3 input event source; native
/// callbacks only enqueue CtWaylandMsg values into the source ring.
/// UI-thread only and not thread-safe: native callbacks mutate configure and
/// activation state while wl_display_dispatch*() runs on that thread.
class CtPlatformWindowWayland final : public CtPlatformWindow {
public:
    CtPlatformWindowWayland(const char* title, int width, int height);

    /// Secondary window that shares an already-connected wl_display instead
    /// of opening a second connection (docs/ui/17 D11 RHI6 same-display rule).
    /// `sharedDisplay` is borrowed and must outlive this window; this window
    /// binds its own globals but never disconnects the borrowed display.
    CtPlatformWindowWayland(const char* title, int width, int height,
                            void* sharedDisplay);
    ~CtPlatformWindowWayland() override;

    CtPlatformWindowWayland(const CtPlatformWindowWayland&) = delete;
    CtPlatformWindowWayland& operator=(const CtPlatformWindowWayland&) = delete;

    CtSize surfaceSize() const noexcept override;
    void show() override;
    void hide() noexcept override;
    std::shared_ptr<crisp::event::CtEventSource> eventSource() override;

    /// True when connect/bind/create failed; callers must check first.
    bool isNull() const noexcept;

    /// True after xdg_toplevel.close was observed.
    bool closeRequested() const noexcept;

    /// True after xdg_toplevel.configure reported the activated state.
    bool isActive() const noexcept;

    /// Borrowed wl_display* for GL device creation. Empty on failure.
    void* nativeDisplay() const noexcept;

    /// Borrowed handle owned by this window. m_display equals nativeDisplay().
    const crisp::platform::CtWaylandWindowHandle* nativeHandle() const noexcept;

    /// Store a resize intent; completion arrives through applyConfigure().
    void resize(int width, int height) noexcept;

    /// Apply a pending configure: ack -> EGL resize (if present) -> commit.
    void applyConfigure(std::uint32_t serial, int width, int height) noexcept;

    /// Lazily create the wl_egl_window once. No-op when no surface exists.
    bool ensureEglWindow() noexcept;

    /// Destroy the lazy EGL window if present; hide() deliberately does not.
    void destroyEglWindow() noexcept;

    /// Test-only view of the ordered configure operations.
    const CtWaylandWindowCallLog* callLogForTest() const noexcept;

    /// Test-only reset of the operation log.
    void clearCallLogForTest() noexcept;

    /// Test-only suppression of native side effects while keeping state and
    /// call-log semantics; native cleanup in the destructor still runs.
    void setNativeCallsDisabledForTest(bool disabled) noexcept;

private:
    bool initializeNative(const char* title, void* sharedDisplay) noexcept;
    /// Create wl_surface + xdg_surface + xdg_toplevel and store them. Rolls
    /// back the partial chain on failure. Connection globals must be bound.
    bool createSurfaceObjects() noexcept;
    /// Release only the connection's global proxies, or also disconnect when
    /// this window owns the display. Used on early setup failure.
    void releaseConnection() noexcept;
    bool initializeEventSource() noexcept;
    void releaseNative() noexcept;
    void recordCall(CtWaylandWindowOp op) noexcept;
    void enqueueToSource(const wayland::CtWaylandMsg& msg) noexcept;

    /// Configure handler registered with the source; runs on poll(), not in
    /// a libwayland callback. Completes ack -> resize -> commit.
    static void applyConfigureThunk(void* data, std::uint32_t serial,
                                    int width, int height) noexcept;

    static void handleWmBasePing(void* data, std::uint32_t serial) noexcept;
    static void handleSurfaceConfigure(void* data, std::uint32_t serial) noexcept;
    static void handleToplevelConfigure(void* data, int width, int height,
                                        const std::uint32_t* states,
                                        std::size_t stateCount) noexcept;
    static void handleToplevelClose(void* data) noexcept;

    void* m_display = nullptr;    ///< borrowed wl_display*, same as connection
    void* m_surface = nullptr;    ///< owned wl_surface*
    void* m_xdgSurface = nullptr; ///< owned xdg_surface*
    void* m_xdgToplevel = nullptr; ///< owned xdg_toplevel*
    wayland::CtWaylandConnection m_connection{};
    wayland::CtXdgListenerState m_xdgListenerState{};
    int m_width = 0;
    int m_height = 0;
    int m_pendingWidth = 0;
    int m_pendingHeight = 0;
    bool m_pendingActivated = false;
    bool m_visible = false;
    bool m_closeRequested = false;
    bool m_activated = false;
    bool m_ownsDisplay = true; ///< false when sharing a borrowed display
    bool m_nativeCallsDisabledForTest = false;
    crisp::platform::CtWaylandWindowHandle m_nativeHandle{};
    CtWaylandWindowCallLog m_callLog{};
    std::shared_ptr<CtWaylandEventSource<CtUiEventSet>> m_inputSource;
    std::shared_ptr<crisp::event::CtEventSource> m_eventSource;
};

} // namespace crisp::ui
