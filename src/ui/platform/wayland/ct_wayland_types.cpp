// ct_wayland_types.cpp - Wayland value helpers + registry/connection.
// Native libwayland types stay inside guarded implementation TUs. The ring
// helpers below are portable and are always compiled so logic-only test
// binaries can link the W-UI3 event source without libwayland.

#include "ct_wayland_types.h"

namespace crisp::ui::wayland {

void CtWaylandMsgRing::push(const CtWaylandMsg& msg) noexcept {
    if ((m_tail + 1u) % kCapacity == m_head) {
        ++m_dropped;
        return;
    }
    m_ring[m_tail] = msg;
    m_tail = (m_tail + 1u) % kCapacity;
}

bool CtWaylandMsgRing::pop(CtWaylandMsg* out) noexcept {
    if (m_head == m_tail)
        return false;
    if (out != nullptr)
        *out = m_ring[m_head];
    m_head = (m_head + 1u) % kCapacity;
    return true;
}

void CtWaylandMsgRing::clear() noexcept {
    m_head = 0;
    m_tail = 0;
}

} // namespace crisp::ui::wayland

#ifdef CRISP_UI_WAYLAND

#include <wayland-client.h>

#include <algorithm>
#include <cstring>

#include "ct_wayland_xdg_shell.h"

namespace crisp::ui::wayland {
namespace {

constexpr std::uint32_t kXdgWmBaseMaxVersion = 6u;

/// wl_registry global handler. `data` is the caller-owned CtWaylandConnection;
/// no file-scope mutable state is used.
void registryGlobal(void* data, wl_registry* registry, std::uint32_t name,
                    const char* ifaceName, std::uint32_t version) {
    auto* connection = static_cast<CtWaylandConnection*>(data);
    if (connection == nullptr || ifaceName == nullptr)
        return;
    if (std::strcmp(ifaceName, "wl_compositor") == 0) {
        // Bind the highest version both sides support; xdg-shell W-UI2 needs
        // compositor v6, never more than the local interface advertises.
        const std::uint32_t bound =
            std::min(version, static_cast<std::uint32_t>(
                                  wl_compositor_interface.version));
        connection->m_compositor = wl_registry_bind(
            registry, name, &wl_compositor_interface, bound);
    } else if (std::strcmp(ifaceName, "wl_seat") == 0) {
        // W-UI3 needs pointer v8/v9 (axis_value120 / relative_direction), so
        // bind the highest locally advertised seat version, not a v5 cap.
        const std::uint32_t bound = std::min(
            version, static_cast<std::uint32_t>(wl_seat_interface.version));
        connection->m_seat =
            wl_registry_bind(registry, name, &wl_seat_interface, bound);
    } else if (std::strcmp(ifaceName, "xdg_wm_base") == 0) {
        // Hand-written v6 table; binding uses the same registry path as the
        // core globals. Missing xdg_wm_base is a window-level degradation.
        const std::uint32_t bound = std::min(version, kXdgWmBaseMaxVersion);
        const auto* iface =
            static_cast<const wl_interface*>(xdgWmBaseNativeInterface());
        if (iface != nullptr) {
            connection->m_xdgWmBase =
                wl_registry_bind(registry, name, iface, bound);
        }
    }
}

const wl_registry_listener kRegistryListener = {registryGlobal, nullptr};

/// Bind core globals through the registry on an already-open display.
/// `out` must have m_display set and m_* globals cleared by the caller.
/// A wl_seat is optional: headless Weston advertises none, and input degrades
/// gracefully in CtPlatformWindowWayland::initializeEventSource(). Only the
/// compositor is required to create a surface; xdg_wm_base is validated at
/// the window layer.
bool bindGlobals(CtWaylandConnection* out) noexcept {
    auto* display = static_cast<wl_display*>(out->m_display);
    wl_registry* registry = wl_display_get_registry(display);
    if (registry == nullptr)
        return false;
    wl_registry_add_listener(registry, &kRegistryListener, out);
    wl_display_roundtrip(display);
    wl_registry_destroy(registry);
    return out->m_compositor != nullptr;
}

} // namespace

bool connectWayland(CtWaylandConnection* out) noexcept {
    if (out == nullptr)
        return false;
    *out = CtWaylandConnection{};
    auto* display = static_cast<wl_display*>(wl_display_connect(nullptr));
    if (display == nullptr)
        return false;
    out->m_display = display;
    if (!bindGlobals(out)) {
        disconnectWayland(*out);
        return false;
    }
    return true;
}

bool connectWaylandOn(void* display, CtWaylandConnection* out) noexcept {
    if (display == nullptr || out == nullptr)
        return false;
    *out = CtWaylandConnection{};
    out->m_display = display; // borrowed; never disconnected here
    if (!bindGlobals(out)) {
        releaseWaylandGlobals(*out);
        return false;
    }
    return true;
}

void releaseWaylandGlobals(CtWaylandConnection& connection) noexcept {
    destroyXdgWmBase(connection.m_xdgWmBase);
    connection.m_xdgWmBase = nullptr;
    if (connection.m_seat != nullptr) {
        wl_seat_destroy(static_cast<wl_seat*>(connection.m_seat));
        connection.m_seat = nullptr;
    }
    if (connection.m_compositor != nullptr) {
        wl_compositor_destroy(
            static_cast<wl_compositor*>(connection.m_compositor));
        connection.m_compositor = nullptr;
    }
}

void disconnectWayland(CtWaylandConnection& connection) noexcept {
    releaseWaylandGlobals(connection);
    if (connection.m_display != nullptr) {
        wl_display_disconnect(static_cast<wl_display*>(connection.m_display));
        connection.m_display = nullptr;
    }
}

} // namespace crisp::ui::wayland

#endif // CRISP_UI_WAYLAND
