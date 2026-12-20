// ct_wayland_event_source.cpp - native W-UI3 listeners and xkb ownership.
// The only TU allowed to include wayland-client.h and xkbcommon headers.
// No generated protocol headers are used; listener arrays are hand-written.

#include "ct_wayland_event_source.h"

#ifdef CRISP_UI_WAYLAND

#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

#include <poll.h>
#include <sys/mman.h>
#include <unistd.h>

#include <memory>

#endif // CRISP_UI_WAYLAND

namespace crisp::ui {
namespace {

#ifdef CRISP_UI_WAYLAND

constexpr std::uint32_t kXkbKeycodeOffset = 8u;

struct NativeState final {
    ~NativeState() noexcept {
        if (m_state != nullptr)
            xkb_state_unref(m_state);
        if (m_keymap != nullptr)
            xkb_keymap_unref(m_keymap);
        if (m_context != nullptr)
            xkb_context_unref(m_context);
    }

    xkb_context* m_context = nullptr;
    xkb_keymap* m_keymap = nullptr;
    xkb_state* m_state = nullptr;
    wayland::CtWaylandAxisSource m_axisSource =
        wayland::CtWaylandAxisSource::kUnknown;
    CtWaylandNativeCallbacks m_callbacks{};
};

void postMessage(NativeState* state,
                 const wayland::CtWaylandMsg& msg) noexcept {
    if (state != nullptr && state->m_callbacks.m_onMessage != nullptr)
        state->m_callbacks.m_onMessage(state->m_callbacks.m_data, msg);
}

void postModifiers(NativeState* state, std::uint32_t mods) noexcept {
    if (state != nullptr && state->m_callbacks.m_onModifiers != nullptr)
        state->m_callbacks.m_onModifiers(state->m_callbacks.m_data, mods);
}

std::uint32_t effectiveModifiers(NativeState* state) noexcept {
    if (state == nullptr || state->m_keymap == nullptr ||
        state->m_state == nullptr)
        return 0;
    const xkb_mod_mask_t active = xkb_state_serialize_mods(
        state->m_state, XKB_STATE_MODS_EFFECTIVE);
    std::uint32_t out = crisp::input::CtModifiers::kNone;
    const xkb_mod_index_t shift =
        xkb_keymap_mod_get_index(state->m_keymap, XKB_MOD_NAME_SHIFT);
    const xkb_mod_index_t control =
        xkb_keymap_mod_get_index(state->m_keymap, XKB_MOD_NAME_CTRL);
    const xkb_mod_index_t alt =
        xkb_keymap_mod_get_index(state->m_keymap, XKB_MOD_NAME_ALT);
    const xkb_mod_index_t super =
        xkb_keymap_mod_get_index(state->m_keymap, XKB_MOD_NAME_LOGO);
    if (shift != XKB_MOD_INVALID && (active & (1u << shift)) != 0)
        out |= crisp::input::CtModifiers::kShift;
    if (control != XKB_MOD_INVALID && (active & (1u << control)) != 0)
        out |= crisp::input::CtModifiers::kControl;
    if (alt != XKB_MOD_INVALID && (active & (1u << alt)) != 0)
        out |= crisp::input::CtModifiers::kAlt;
    if (super != XKB_MOD_INVALID && (active & (1u << super)) != 0)
        out |= crisp::input::CtModifiers::kMeta;
    return out;
}

void replaceKeymap(NativeState* state, int fd, std::uint32_t size) noexcept {
    if (state == nullptr || state->m_context == nullptr || fd < 0 ||
        size == 0)
        return;
    void* mapped = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (mapped == MAP_FAILED)
        return;
    xkb_keymap* keymap = xkb_keymap_new_from_string(
        state->m_context, static_cast<const char*>(mapped),
        XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
    munmap(mapped, size);
    if (keymap == nullptr)
        return;
    if (state->m_state != nullptr)
        xkb_state_unref(state->m_state);
    if (state->m_keymap != nullptr)
        xkb_keymap_unref(state->m_keymap);
    state->m_keymap = keymap;
    state->m_state = xkb_state_new(keymap);
}

struct SeatListener final {
    void (*capabilities)(void* data, wl_proxy* proxy, std::uint32_t caps);
    void (*name)(void* data, wl_proxy* proxy, const char* name);
};
struct PointerListener final {
    void (*enter)(void* data, wl_proxy* proxy, std::uint32_t serial,
                  wl_surface* surface, wl_fixed_t x, wl_fixed_t y);
    void (*leave)(void* data, wl_proxy* proxy, std::uint32_t serial,
                  wl_surface* surface);
    void (*motion)(void* data, wl_proxy* proxy, std::uint32_t time,
                   wl_fixed_t x, wl_fixed_t y);
    void (*button)(void* data, wl_proxy* proxy, std::uint32_t serial,
                   std::uint32_t time, std::uint32_t button,
                   std::uint32_t state);
    void (*axis)(void* data, wl_proxy* proxy, std::uint32_t time,
                 std::uint32_t axis, wl_fixed_t value);
    void (*frame)(void* data, wl_proxy* proxy);
    void (*axisSource)(void* data, wl_proxy* proxy, std::uint32_t source);
    void (*axisStop)(void* data, wl_proxy* proxy, std::uint32_t time,
                     std::uint32_t axis);
    void (*axisValue120)(void* data, wl_proxy* proxy, std::uint32_t axis,
                         std::int32_t value120);
    void (*axisRelativeDirection)(void* data, wl_proxy* proxy,
                                  std::uint32_t axis, std::uint32_t direction);
};
struct KeyboardListener final {
    void (*keymap)(void* data, wl_proxy* proxy, std::uint32_t format, int fd,
                   std::uint32_t size);
    void (*enter)(void* data, wl_proxy* proxy, std::uint32_t serial,
                  wl_surface* surface, wl_array* keys);
    void (*leave)(void* data, wl_proxy* proxy, std::uint32_t serial,
                  wl_surface* surface);
    void (*key)(void* data, wl_proxy* proxy, std::uint32_t serial,
                std::uint32_t time, std::uint32_t key, std::uint32_t state);
    void (*modifiers)(void* data, wl_proxy* proxy, std::uint32_t serial,
                      std::uint32_t depressed, std::uint32_t latched,
                      std::uint32_t locked, std::uint32_t group);
    void (*repeatInfo)(void* data, wl_proxy* proxy, std::int32_t rate,
                       std::int32_t delay);
};

SeatListener kSeatListener = {
    [](void*, wl_proxy*, std::uint32_t) {},
    [](void*, wl_proxy*, const char*) {},
};

PointerListener kPointerListener = {
    [](void* data, wl_proxy*, std::uint32_t, wl_surface*, wl_fixed_t x,
       wl_fixed_t y) {
        wayland::CtWaylandMsg msg;
        msg.type = wayland::CtWaylandMsgType::kEnter;
        msg.x = wl_fixed_to_int(x);
        msg.y = wl_fixed_to_int(y);
        postMessage(static_cast<NativeState*>(data), msg);
    },
    [](void* data, wl_proxy*, std::uint32_t, wl_surface*) {
        wayland::CtWaylandMsg msg;
        msg.type = wayland::CtWaylandMsgType::kLeave;
        postMessage(static_cast<NativeState*>(data), msg);
    },
    [](void* data, wl_proxy*, std::uint32_t time, wl_fixed_t x, wl_fixed_t y) {
        wayland::CtWaylandMsg msg;
        msg.type = wayland::CtWaylandMsgType::kMotion;
        msg.time = time;
        msg.x = wl_fixed_to_int(x);
        msg.y = wl_fixed_to_int(y);
        postMessage(static_cast<NativeState*>(data), msg);
    },
    [](void* data, wl_proxy*, std::uint32_t, std::uint32_t time,
       std::uint32_t button, std::uint32_t state) {
        wayland::CtWaylandMsg msg;
        msg.type = (state == 1u) ? wayland::CtWaylandMsgType::kButtonPress
                                 : wayland::CtWaylandMsgType::kButtonRelease;
        msg.time = time;
        msg.button = button;
        postMessage(static_cast<NativeState*>(data), msg);
    },
    [](void* data, wl_proxy*, std::uint32_t time, std::uint32_t axis,
       wl_fixed_t value) {
        auto* state = static_cast<NativeState*>(data);
        wayland::CtWaylandMsg msg;
        msg.type = wayland::CtWaylandMsgType::kAxis;
        msg.time = time;
        msg.axis = static_cast<std::uint8_t>(axis);
        msg.axisValue = wl_fixed_to_int(value);
        msg.axisSource = (state == nullptr)
                             ? wayland::CtWaylandAxisSource::kUnknown
                             : state->m_axisSource;
        postMessage(state, msg);
    },
    [](void* data, wl_proxy*) {
        wayland::CtWaylandMsg msg;
        msg.type = wayland::CtWaylandMsgType::kFrame;
        postMessage(static_cast<NativeState*>(data), msg);
    },
    [](void* data, wl_proxy*, std::uint32_t source) {
        auto* state = static_cast<NativeState*>(data);
        if (state == nullptr)
            return;
        state->m_axisSource =
            (source == 1u) ? wayland::CtWaylandAxisSource::kWheel
                           : wayland::CtWaylandAxisSource::kFinger;
    },
    [](void* data, wl_proxy*, std::uint32_t time, std::uint32_t axis) {
        wayland::CtWaylandMsg msg;
        msg.type = wayland::CtWaylandMsgType::kAxisStop;
        msg.time = time;
        msg.axis = static_cast<std::uint8_t>(axis);
        postMessage(static_cast<NativeState*>(data), msg);
    },
    [](void* data, wl_proxy*, std::uint32_t axis, std::int32_t value120) {
        auto* state = static_cast<NativeState*>(data);
        wayland::CtWaylandMsg msg;
        msg.type = wayland::CtWaylandMsgType::kAxisValue120;
        msg.axis = static_cast<std::uint8_t>(axis);
        msg.axisValue120 = value120;
        msg.axisSource = (state == nullptr)
                             ? wayland::CtWaylandAxisSource::kUnknown
                             : state->m_axisSource;
        postMessage(state, msg);
    },
    [](void*, wl_proxy*, std::uint32_t, std::uint32_t) {},
};

KeyboardListener kKeyboardListener = {
    [](void* data, wl_proxy*, std::uint32_t format, int fd,
       std::uint32_t size) {
        if (format == 1u) // XKB_KEYMAP_FORMAT_TEXT_V1
            replaceKeymap(static_cast<NativeState*>(data), fd, size);
        else
            close(fd);
    },
    [](void*, wl_proxy*, std::uint32_t, wl_surface*, wl_array*) {},
    [](void*, wl_proxy*, std::uint32_t, wl_surface*) {},
    [](void* data, wl_proxy*, std::uint32_t, std::uint32_t time,
       std::uint32_t key, std::uint32_t state) {
        auto* native = static_cast<NativeState*>(data);
        wayland::CtWaylandMsg msg;
        msg.type = (state == 1u) ? wayland::CtWaylandMsgType::kKeyPress
                                 : wayland::CtWaylandMsgType::kKeyRelease;
        msg.time = time;
        msg.keyCode = key;
        msg.state = effectiveModifiers(native);
        if (native != nullptr && native->m_state != nullptr) {
            const xkb_keycode_t code = key + kXkbKeycodeOffset;
            xkb_state_update_key(native->m_state, code,
                                 (state == 1u) ? XKB_KEY_DOWN : XKB_KEY_UP);
            msg.keySym = static_cast<std::uint32_t>(
                xkb_state_key_get_one_sym(native->m_state, code));
        }
        postMessage(native, msg);
    },
    [](void* data, wl_proxy*, std::uint32_t, std::uint32_t depressed,
       std::uint32_t latched, std::uint32_t locked, std::uint32_t group) {
        auto* native = static_cast<NativeState*>(data);
        if (native != nullptr && native->m_state != nullptr)
            xkb_state_update_mask(native->m_state, depressed, latched, locked,
                                  0, 0, group);
        postModifiers(native, effectiveModifiers(native));
    },
    [](void* data, wl_proxy*, std::int32_t rate, std::int32_t delay) {
        wayland::CtWaylandMsg msg;
        msg.type = wayland::CtWaylandMsgType::kRepeatInfo;
        msg.state = static_cast<std::uint32_t>(rate > 0 ? rate : 0);
        msg.x = static_cast<int>(delay > 0 ? delay : 0);
        postMessage(static_cast<NativeState*>(data), msg);
    },
};

#endif // CRISP_UI_WAYLAND

} // namespace

#ifdef CRISP_UI_WAYLAND

bool acquireWaylandInputObjects(void* seat, void** pointer,
                                void** keyboard) noexcept {
    if (pointer == nullptr || keyboard == nullptr)
        return false;
    *pointer = nullptr;
    *keyboard = nullptr;
    if (seat == nullptr)
        return false;
    // libwayland objects are wl_proxy-derived C structs (wl_proxy is the
    // first member); the reinterpret_cast restores the concrete object type.
    auto* proxy = static_cast<wl_proxy*>(seat);
    auto* seatObject = reinterpret_cast<wl_seat*>(proxy);
    *pointer = wl_seat_get_pointer(seatObject);
    *keyboard = wl_seat_get_keyboard(seatObject);
    if (*pointer == nullptr || *keyboard == nullptr) {
        releaseWaylandInputObjects(*pointer, *keyboard);
        return false;
    }
    return true;
}

void releaseWaylandInputObjects(void* pointer, void* keyboard) noexcept {
    if (keyboard != nullptr)
        wl_keyboard_destroy(static_cast<wl_keyboard*>(keyboard));
    if (pointer != nullptr)
        wl_pointer_destroy(static_cast<wl_pointer*>(pointer));
}

bool attachWaylandInputListeners(
    void* source, const wayland::CtWaylandBindings& bindings,
    const CtWaylandNativeCallbacks& callbacks, void** outState) noexcept {
    if (outState == nullptr)
        return false;
    *outState = nullptr;
    // A compositor may omit wl_seat (e.g. headless); input then degrades.
    if (bindings.m_seat == nullptr || bindings.m_pointer == nullptr ||
        bindings.m_keyboard == nullptr)
        return false;
    // RAII: ownership transfers to the source only after all three listeners
    // attach successfully; every early return releases xkb state via ~NativeState.
    std::unique_ptr<NativeState> state = std::make_unique<NativeState>();
    state->m_callbacks = callbacks;
    state->m_context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (state->m_context == nullptr)
        return false;
    // wl_proxy_add_listener stores the implementation array and data pointer;
    // the state lives as long as the source that owns it. Each listener struct
    // is layout-compatible with the function-pointer array libwayland expects;
    // the reinterpret_cast is the standard way to pass a typed listener table.
    auto* seatArray = reinterpret_cast<void (**)(void)>(&kSeatListener);
    auto* pointerArray = reinterpret_cast<void (**)(void)>(&kPointerListener);
    auto* keyboardArray = reinterpret_cast<void (**)(void)>(&kKeyboardListener);
    NativeState* raw = state.get();
    const bool ok =
        wl_proxy_add_listener(static_cast<wl_proxy*>(bindings.m_seat),
                              seatArray, raw) == 0 &&
        wl_proxy_add_listener(static_cast<wl_proxy*>(bindings.m_pointer),
                              pointerArray, raw) == 0 &&
        wl_proxy_add_listener(static_cast<wl_proxy*>(bindings.m_keyboard),
                              keyboardArray, raw) == 0;
    (void)source;
    if (!ok)
        return false;
    *outState = state.release();
    return true;
}

void destroyWaylandInputState(void* nativeState) noexcept {
    std::default_delete<NativeState>{}(static_cast<NativeState*>(nativeState));
}

bool pumpWaylandDisplay(void* display) noexcept {
    if (display == nullptr)
        return false;
    auto* waylandDisplay = static_cast<wl_display*>(display);
    wl_display_flush(waylandDisplay);
    pollfd descriptor{};
    descriptor.fd = wl_display_get_fd(waylandDisplay);
    descriptor.events = POLLIN;
    const int ready = poll(&descriptor, 1, 0);
    if (ready < 0 || (descriptor.revents & (POLLERR | POLLHUP)) != 0)
        return false;
    if (ready > 0 && (descriptor.revents & POLLIN) != 0)
        wl_display_dispatch(waylandDisplay);
    else
        wl_display_dispatch_pending(waylandDisplay);
    wl_display_flush(waylandDisplay);
    return true;
}

#else // CRISP_UI_WAYLAND

bool acquireWaylandInputObjects(void*, void** pointer,
                                void** keyboard) noexcept {
    if (pointer != nullptr)
        *pointer = nullptr;
    if (keyboard != nullptr)
        *keyboard = nullptr;
    return false;
}

void releaseWaylandInputObjects(void*, void*) noexcept {}

bool attachWaylandInputListeners(void*, const wayland::CtWaylandBindings&,
                                 const CtWaylandNativeCallbacks&,
                                 void** outState) noexcept {
    if (outState != nullptr)
        *outState = nullptr;
    return false;
}

void destroyWaylandInputState(void*) noexcept {}

bool pumpWaylandDisplay(void*) noexcept {
    return true;
}

#endif // CRISP_UI_WAYLAND

// Explicit instantiation emits the out-of-line source vtable.
template class CtWaylandEventSource<CtUiEventSet>;

} // namespace crisp::ui
