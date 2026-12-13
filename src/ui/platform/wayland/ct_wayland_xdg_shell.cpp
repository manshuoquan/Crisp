// ct_wayland_xdg_shell.cpp - hand-written xdg-shell v6 tables and adapters.
// No wayland-scanner, XML input, or build-time source generation is used.

#include "ct_wayland_xdg_shell.h"

#ifdef CRISP_UI_WAYLAND

#include <wayland-client.h>

#include <cstring>

#endif // CRISP_UI_WAYLAND

namespace crisp::ui::wayland {
namespace {

// xdg_wm_base v6: destroy(0), create_positioner(1), get_xdg_surface(2),
// pong(3). Event: ping(0).
const CtXdgMessageInfo kWmBaseRequestsInfo[] = {
    {"destroy", "", true},
    {"create_positioner", "n", false},
    {"get_xdg_surface", "no", false},
    {"pong", "u", false},
};
const CtXdgMessageInfo kWmBaseEventsInfo[] = {{"ping", "u", false}};
const CtXdgInterfaceInfo kWmBaseInfo = {
    "xdg_wm_base", 6, kWmBaseRequestsInfo,
    sizeof(kWmBaseRequestsInfo) / sizeof(kWmBaseRequestsInfo[0]),
    kWmBaseEventsInfo, sizeof(kWmBaseEventsInfo) / sizeof(kWmBaseEventsInfo[0])};

// xdg_surface v6: destroy(0), get_xdg_toplevel(1), get_xdg_popup(2),
// ack_configure(3). Event: configure(0).
// get_xdg_popup is never called, but its authoritative wire signature is kept
// as a fact record; logic tests only lock the slot/opcode/destroy contract.
const CtXdgMessageInfo kSurfaceRequestsInfo[] = {
    {"destroy", "", true},
    {"get_xdg_toplevel", "n", false},
    {"get_xdg_popup", "n?ooouii", false},
    {"ack_configure", "u", false},
};
const CtXdgMessageInfo kSurfaceEventsInfo[] = {{"configure", "u", false}};
const CtXdgInterfaceInfo kSurfaceInfo = {
    "xdg_surface", 6, kSurfaceRequestsInfo,
    sizeof(kSurfaceRequestsInfo) / sizeof(kSurfaceRequestsInfo[0]),
    kSurfaceEventsInfo, sizeof(kSurfaceEventsInfo) / sizeof(kSurfaceEventsInfo[0])};

// xdg_toplevel v6: requests 0..13 (destroy included); events configure(0),
// close(1), configure_bounds(2), wm_capabilities(3).
const CtXdgMessageInfo kToplevelRequestsInfo[] = {
    {"set_parent", "?o", false},
    {"set_title", "s", false},
    {"set_app_id", "s", false},
    {"show_window_menu", "ouii", false},
    {"move", "ou", false},
    {"resize", "ouu", false},
    {"set_max_size", "ii", false},
    {"set_min_size", "ii", false},
    {"set_maximized", "", false},
    {"unmaximize", "", false},
    {"set_fullscreen", "?o", false},
    {"unset_fullscreen", "", false},
    {"set_minimized", "", false},
    {"destroy", "", true},
};
const CtXdgMessageInfo kToplevelEventsInfo[] = {
    {"configure", "iiia", false},
    {"close", "", false},
    {"configure_bounds", "ii", false},
    {"wm_capabilities", "a", false},
};
const CtXdgInterfaceInfo kToplevelInfo = {
    "xdg_toplevel", 6, kToplevelRequestsInfo,
    sizeof(kToplevelRequestsInfo) / sizeof(kToplevelRequestsInfo[0]),
    kToplevelEventsInfo,
    sizeof(kToplevelEventsInfo) / sizeof(kToplevelEventsInfo[0])};

} // namespace

const CtXdgInterfaceInfo& xdgWmBaseInterfaceInfo() noexcept {
    return kWmBaseInfo;
}

const CtXdgInterfaceInfo& xdgSurfaceInterfaceInfo() noexcept {
    return kSurfaceInfo;
}

const CtXdgInterfaceInfo& xdgToplevelInterfaceInfo() noexcept {
    return kToplevelInfo;
}

#ifdef CRISP_UI_WAYLAND
namespace {

// Native wl_message arrays mirror the portable snapshots above. All types are
// nullptr: new_id calls pass the target interface explicitly through
// wl_proxy_marshal_flags, which keeps the wire encoding unchanged.
const wl_message kWmBaseRequests[] = {
    {"destroy", "", nullptr},
    {"create_positioner", "n", nullptr},
    {"get_xdg_surface", "no", nullptr},
    {"pong", "u", nullptr},
};
const wl_message kWmBaseEvents[] = {{"ping", "u", nullptr}};
const wl_interface kWmBaseInterface = {
    "xdg_wm_base", 6, 4, kWmBaseRequests, 1, kWmBaseEvents, nullptr};

const wl_message kSurfaceRequests[] = {
    {"destroy", "", nullptr},
    {"get_xdg_toplevel", "n", nullptr},
    {"get_xdg_popup", "n?ooouii", nullptr},
    {"ack_configure", "u", nullptr},
};
const wl_message kSurfaceEvents[] = {{"configure", "u", nullptr}};
const wl_interface kXdgSurfaceInterface = {
    "xdg_surface", 6, 4, kSurfaceRequests, 1, kSurfaceEvents, nullptr};

const wl_message kToplevelRequests[] = {
    {"set_parent", "?o", nullptr},
    {"set_title", "s", nullptr},
    {"set_app_id", "s", nullptr},
    {"show_window_menu", "ouii", nullptr},
    {"move", "ou", nullptr},
    {"resize", "ouu", nullptr},
    {"set_max_size", "ii", nullptr},
    {"set_min_size", "ii", nullptr},
    {"set_maximized", "", nullptr},
    {"unmaximize", "", nullptr},
    {"set_fullscreen", "?o", nullptr},
    {"unset_fullscreen", "", nullptr},
    {"set_minimized", "", nullptr},
    {"destroy", "", nullptr},
};
const wl_message kToplevelEvents[] = {
    {"configure", "iiia", nullptr},
    {"close", "", nullptr},
    {"configure_bounds", "ii", nullptr},
    {"wm_capabilities", "a", nullptr},
};
const wl_interface kXdgToplevelInterface = {
    "xdg_toplevel", 6, 14, kToplevelRequests, 4, kToplevelEvents, nullptr};

// Wire-derived mirrors read the native table fields directly, so a drift in
// name/signature/count is visible to the portable logic tests.
const CtXdgMessageInfo kWmBaseWireRequestsInfo[] = {
    {kWmBaseRequests[0].name, kWmBaseRequests[0].signature, true},
    {kWmBaseRequests[1].name, kWmBaseRequests[1].signature, false},
    {kWmBaseRequests[2].name, kWmBaseRequests[2].signature, false},
    {kWmBaseRequests[3].name, kWmBaseRequests[3].signature, false},
};
const CtXdgMessageInfo kWmBaseWireEventsInfo[] = {
    {kWmBaseEvents[0].name, kWmBaseEvents[0].signature, false},
};
const CtXdgInterfaceInfo kWmBaseWireInfo = {
    kWmBaseInterface.name, kWmBaseInterface.version, kWmBaseWireRequestsInfo,
    static_cast<std::size_t>(kWmBaseInterface.request_count),
    kWmBaseWireEventsInfo,
    static_cast<std::size_t>(kWmBaseInterface.event_count)};

const CtXdgMessageInfo kSurfaceWireRequestsInfo[] = {
    {kSurfaceRequests[0].name, kSurfaceRequests[0].signature, true},
    {kSurfaceRequests[1].name, kSurfaceRequests[1].signature, false},
    {kSurfaceRequests[2].name, kSurfaceRequests[2].signature, false},
    {kSurfaceRequests[3].name, kSurfaceRequests[3].signature, false},
};
const CtXdgMessageInfo kSurfaceWireEventsInfo[] = {
    {kSurfaceEvents[0].name, kSurfaceEvents[0].signature, false},
};
const CtXdgInterfaceInfo kSurfaceWireInfo = {
    kXdgSurfaceInterface.name, kXdgSurfaceInterface.version,
    kSurfaceWireRequestsInfo,
    static_cast<std::size_t>(kXdgSurfaceInterface.request_count),
    kSurfaceWireEventsInfo,
    static_cast<std::size_t>(kXdgSurfaceInterface.event_count)};

const CtXdgMessageInfo kToplevelWireRequestsInfo[] = {
    {kToplevelRequests[0].name, kToplevelRequests[0].signature, false},
    {kToplevelRequests[1].name, kToplevelRequests[1].signature, false},
    {kToplevelRequests[2].name, kToplevelRequests[2].signature, false},
    {kToplevelRequests[3].name, kToplevelRequests[3].signature, false},
    {kToplevelRequests[4].name, kToplevelRequests[4].signature, false},
    {kToplevelRequests[5].name, kToplevelRequests[5].signature, false},
    {kToplevelRequests[6].name, kToplevelRequests[6].signature, false},
    {kToplevelRequests[7].name, kToplevelRequests[7].signature, false},
    {kToplevelRequests[8].name, kToplevelRequests[8].signature, false},
    {kToplevelRequests[9].name, kToplevelRequests[9].signature, false},
    {kToplevelRequests[10].name, kToplevelRequests[10].signature, false},
    {kToplevelRequests[11].name, kToplevelRequests[11].signature, false},
    {kToplevelRequests[12].name, kToplevelRequests[12].signature, false},
    {kToplevelRequests[13].name, kToplevelRequests[13].signature, true},
};
const CtXdgMessageInfo kToplevelWireEventsInfo[] = {
    {kToplevelEvents[0].name, kToplevelEvents[0].signature, false},
    {kToplevelEvents[1].name, kToplevelEvents[1].signature, false},
    {kToplevelEvents[2].name, kToplevelEvents[2].signature, false},
    {kToplevelEvents[3].name, kToplevelEvents[3].signature, false},
};
const CtXdgInterfaceInfo kToplevelWireInfo = {
    kXdgToplevelInterface.name, kXdgToplevelInterface.version,
    kToplevelWireRequestsInfo,
    static_cast<std::size_t>(kXdgToplevelInterface.request_count),
    kToplevelWireEventsInfo,
    static_cast<std::size_t>(kXdgToplevelInterface.event_count)};

// Native listener signatures mirror the v6 event signatures exactly. xdg
// proxies are carried as wl_proxy*; no generated protocol header is allowed.
struct WmBaseListener final {
    void (*ping)(void* data, wl_proxy* proxy, std::uint32_t serial);
};
struct SurfaceListener final {
    void (*configure)(void* data, wl_proxy* proxy, std::uint32_t serial);
};
struct ToplevelListener final {
    void (*configure)(void* data, wl_proxy* proxy, std::int32_t width,
                      std::int32_t height, wl_array* states);
    void (*close)(void* data, wl_proxy* proxy);
    void (*configureBounds)(void* data, wl_proxy* proxy, std::int32_t width,
                            std::int32_t height);
    void (*wmCapabilities)(void* data, wl_proxy* proxy, wl_array* caps);
};

WmBaseListener kWmBaseListener = {
    [](void* data, wl_proxy* proxy, std::uint32_t serial) {
        auto* state = static_cast<CtXdgListenerState*>(data);
        if (state != nullptr && state->m_onWmBasePing != nullptr)
            state->m_onWmBasePing(state->m_userData, serial);
        pongXdgWmBase(proxy, serial);
    },
};
SurfaceListener kSurfaceListener = {
    [](void* data, wl_proxy*, std::uint32_t serial) {
        auto* state = static_cast<CtXdgListenerState*>(data);
        if (state != nullptr && state->m_onSurfaceConfigure != nullptr)
            state->m_onSurfaceConfigure(state->m_userData, serial);
    },
};
ToplevelListener kToplevelListener = {
    [](void* data, wl_proxy*, std::int32_t width, std::int32_t height,
       wl_array* states) {
        auto* state = static_cast<CtXdgListenerState*>(data);
        if (state == nullptr || state->m_onToplevelConfigure == nullptr)
            return;
        const auto* values =
            (states == nullptr) ? nullptr
                                : static_cast<const std::uint32_t*>(states->data);
        const std::size_t count =
            (states == nullptr) ? 0u : states->size / sizeof(std::uint32_t);
        state->m_onToplevelConfigure(state->m_userData, static_cast<int>(width),
                                     static_cast<int>(height), values, count);
    },
    [](void* data, wl_proxy*) {
        auto* state = static_cast<CtXdgListenerState*>(data);
        if (state != nullptr && state->m_onToplevelClose != nullptr)
            state->m_onToplevelClose(state->m_userData);
    },
    // v6 events 2/3 exist in the interface table; the listener array must be
    // dense so wl_proxy_add_listener() never indexes past a shorter array.
    [](void*, wl_proxy*, std::int32_t, std::int32_t) {},
    [](void*, wl_proxy*, wl_array*) {},
};

} // namespace

const void* xdgWmBaseNativeInterface() noexcept {
    return &kWmBaseInterface;
}

const CtXdgInterfaceInfo& xdgWmBaseWireInterfaceInfo() noexcept {
    return kWmBaseWireInfo;
}

const CtXdgInterfaceInfo& xdgSurfaceWireInterfaceInfo() noexcept {
    return kSurfaceWireInfo;
}

const CtXdgInterfaceInfo& xdgToplevelWireInterfaceInfo() noexcept {
    return kToplevelWireInfo;
}

void* createXdgSurface(void* wmBase, void* surface) noexcept {
    if (wmBase == nullptr || surface == nullptr)
        return nullptr;
    auto* proxy = static_cast<wl_proxy*>(wmBase);
    // Signature: (proxy, opcode, interface, version, flags, varargs).
    return wl_proxy_marshal_flags(
        proxy, /*get_xdg_surface*/ 2u, &kXdgSurfaceInterface,
        wl_proxy_get_version(proxy), 0u, static_cast<wl_proxy*>(surface));
}

void* createXdgToplevel(void* xdgSurface) noexcept {
    if (xdgSurface == nullptr)
        return nullptr;
    auto* proxy = static_cast<wl_proxy*>(xdgSurface);
    return wl_proxy_marshal_flags(proxy, /*get_xdg_toplevel*/ 1u,
                                  &kXdgToplevelInterface,
                                  wl_proxy_get_version(proxy), 0u);
}

void setXdgToplevelTitle(void* xdgToplevel, const char* title) noexcept {
    if (xdgToplevel == nullptr || title == nullptr)
        return;
    auto* proxy = static_cast<wl_proxy*>(xdgToplevel);
    wl_proxy_marshal_flags(proxy, /*set_title*/ 1u, nullptr,
                           wl_proxy_get_version(proxy), 0u, title);
}

void ackXdgConfigure(void* xdgSurface, std::uint32_t serial) noexcept {
    if (xdgSurface == nullptr)
        return;
    auto* proxy = static_cast<wl_proxy*>(xdgSurface);
    wl_proxy_marshal_flags(proxy, /*ack_configure*/ 3u, nullptr,
                           wl_proxy_get_version(proxy), 0u, serial);
}

void pongXdgWmBase(void* wmBase, std::uint32_t serial) noexcept {
    if (wmBase == nullptr)
        return;
    auto* proxy = static_cast<wl_proxy*>(wmBase);
    wl_proxy_marshal_flags(proxy, /*pong*/ 3u, nullptr,
                           wl_proxy_get_version(proxy), 0u, serial);
}

void destroyXdgToplevel(void* xdgToplevel) noexcept {
    if (xdgToplevel == nullptr)
        return;
    auto* proxy = static_cast<wl_proxy*>(xdgToplevel);
    const std::uint32_t version = wl_proxy_get_version(proxy);
    if (version >= 5u) {
        // The destroy flag sends the wire request and frees the proxy; calling
        // wl_proxy_destroy() again on the same pointer would be a double free.
        wl_proxy_marshal_flags(proxy,
                               /*destroy*/ kXdgToplevelDestroyOpcode, nullptr,
                               version, WL_MARSHAL_FLAG_DESTROY);
        return;
    }
    // xdg_toplevel.destroy was added in v5. Older proxies have no destroy
    // opcode, so only the local proxy is released; never both paths.
    wl_proxy_destroy(proxy);
}

void destroyXdgSurface(void* xdgSurface) noexcept {
    if (xdgSurface == nullptr)
        return;
    auto* proxy = static_cast<wl_proxy*>(xdgSurface);
    wl_proxy_marshal_flags(proxy,
                           /*destroy*/ kXdgSurfaceDestroyOpcode, nullptr,
                           wl_proxy_get_version(proxy),
                           WL_MARSHAL_FLAG_DESTROY);
}

void destroyXdgWmBase(void* wmBase) noexcept {
    if (wmBase == nullptr)
        return;
    auto* proxy = static_cast<wl_proxy*>(wmBase);
    wl_proxy_marshal_flags(proxy,
                           /*destroy*/ kXdgWmBaseDestroyOpcode, nullptr,
                           wl_proxy_get_version(proxy),
                           WL_MARSHAL_FLAG_DESTROY);
}

bool attachXdgListeners(void* wmBase, void* xdgSurface, void* xdgToplevel,
                        CtXdgListenerState* state) noexcept {
    if (wmBase == nullptr || xdgSurface == nullptr || xdgToplevel == nullptr ||
        state == nullptr)
        return false;

    // wl_proxy_add_listener takes a mutable implementation array; the adapter
    // structs above have the exact native event signature order.
    auto* baseArray = reinterpret_cast<void (**)(void)>(&kWmBaseListener);
    auto* surfaceArray = reinterpret_cast<void (**)(void)>(&kSurfaceListener);
    auto* toplevelArray = reinterpret_cast<void (**)(void)>(&kToplevelListener);
    const int r1 = wl_proxy_add_listener(static_cast<wl_proxy*>(wmBase),
                                         baseArray, state);
    const int r2 = wl_proxy_add_listener(static_cast<wl_proxy*>(xdgSurface),
                                         surfaceArray, state);
    const int r3 = wl_proxy_add_listener(static_cast<wl_proxy*>(xdgToplevel),
                                         toplevelArray, state);
    return r1 == 0 && r2 == 0 && r3 == 0;
}

#else // CRISP_UI_WAYLAND

const void* xdgWmBaseNativeInterface() noexcept {
    return nullptr;
}

const CtXdgInterfaceInfo& xdgWmBaseWireInterfaceInfo() noexcept {
    return xdgWmBaseInterfaceInfo();
}

const CtXdgInterfaceInfo& xdgSurfaceWireInterfaceInfo() noexcept {
    return xdgSurfaceInterfaceInfo();
}

const CtXdgInterfaceInfo& xdgToplevelWireInterfaceInfo() noexcept {
    return xdgToplevelInterfaceInfo();
}

void* createXdgSurface(void*, void*) noexcept {
    return nullptr;
}

void* createXdgToplevel(void*) noexcept {
    return nullptr;
}

void setXdgToplevelTitle(void*, const char*) noexcept {}

void ackXdgConfigure(void*, std::uint32_t) noexcept {}

void pongXdgWmBase(void*, std::uint32_t) noexcept {}

void destroyXdgToplevel(void*) noexcept {}

void destroyXdgSurface(void*) noexcept {}

void destroyXdgWmBase(void*) noexcept {}

bool attachXdgListeners(void*, void*, void*, CtXdgListenerState*) noexcept {
    return false;
}

#endif // CRISP_UI_WAYLAND

} // namespace crisp::ui::wayland
