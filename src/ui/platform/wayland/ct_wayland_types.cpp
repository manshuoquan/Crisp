// ct_wayland_types.cpp - Wayland value helpers + registry/connection (W-UI1).
// The ONLY TU in this layer that includes <wayland-client.h>.

#include "ct_wayland_types.h"

#ifdef CRISP_UI_WAYLAND

#include <wayland-client.h>

#include <algorithm>
#include <cstring>

namespace crisp::ui::wayland {
namespace {

/// wl_registry global handler. `data` is the caller-owned CtWaylandConnection;
/// no file-scope mutable state is used.
void registryGlobal(void* data, wl_registry* registry, std::uint32_t name,
                    const char* interface, std::uint32_t version) {
    auto* connection = static_cast<CtWaylandConnection*>(data);
    if (connection == nullptr || interface == nullptr)
        return;
    if (std::strcmp(interface, "wl_compositor") == 0) {
        // Bind the highest version both sides support; xdg-shell W-UI2 needs
        // compositor v6, never more than the local interface advertises.
        const std::uint32_t bound =
            std::min(version, static_cast<std::uint32_t>(
                                  wl_compositor_interface.version));
        connection->m_compositor = wl_registry_bind(
            registry, name, &wl_compositor_interface, bound);
    } else if (std::strcmp(interface, "wl_seat") == 0) {
        // W-UI3 needs pointer v8/v9 (axis_value120 / relative_direction), so
        // bind the highest locally advertised seat version, not a v5 cap.
        const std::uint32_t bound = std::min(
            version, static_cast<std::uint32_t>(wl_seat_interface.version));
        connection->m_seat =
            wl_registry_bind(registry, name, &wl_seat_interface, bound);
    }
}

const wl_registry_listener kRegistryListener = {registryGlobal, nullptr};

} // namespace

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

bool connectWayland(CtWaylandConnection* out) noexcept {
    if (out == nullptr)
        return false;
    *out = CtWaylandConnection{};
    auto* display = static_cast<wl_display*>(wl_display_connect(nullptr));
    if (display == nullptr)
        return false;
    out->m_display = display;

    wl_registry* registry = wl_display_get_registry(display);
    if (registry == nullptr) {
        disconnectWayland(*out);
        return false;
    }
    wl_registry_add_listener(registry, &kRegistryListener, out);
    wl_display_roundtrip(display);
    wl_registry_destroy(registry);

    if (out->m_compositor == nullptr || out->m_seat == nullptr) {
        disconnectWayland(*out);
        return false;
    }
    return true;
}

void disconnectWayland(CtWaylandConnection& connection) noexcept {
    if (connection.m_seat != nullptr) {
        wl_seat_destroy(static_cast<wl_seat*>(connection.m_seat));
        connection.m_seat = nullptr;
    }
    if (connection.m_compositor != nullptr) {
        wl_compositor_destroy(
            static_cast<wl_compositor*>(connection.m_compositor));
        connection.m_compositor = nullptr;
    }
    if (connection.m_display != nullptr) {
        wl_display_disconnect(static_cast<wl_display*>(connection.m_display));
        connection.m_display = nullptr;
    }
}

} // namespace crisp::ui::wayland

#endif // CRISP_UI_WAYLAND
