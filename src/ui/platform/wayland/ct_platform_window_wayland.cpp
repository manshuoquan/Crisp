// ct_platform_window_wayland.cpp - W-UI2 native window owner.
// Owns the connection, surface, xdg objects, and the lazy EGL window. No
// second wl_display_connect() exists in this layer.

#include "ct_platform_window_wayland.h"

#include <atomic>

#include "../../../event/ct_event_loop.h"

#ifdef CRISP_UI_WAYLAND
#include <wayland-client.h>
#include <wayland-egl.h>

#include "ct_wayland_types.h"
#endif // CRISP_UI_WAYLAND

namespace crisp::ui {
namespace {

constexpr std::uint32_t kXdgToplevelStateActivated = 4u;

} // namespace

void CtWaylandWindowCallLog::push(CtWaylandWindowOp op) noexcept {
    if (m_count >= kCapacity)
        return;
    m_ops[m_count++] = op;
}

CtPlatformWindowWayland::CtPlatformWindowWayland(const char* title, int width,
                                                 int height)
    : CtPlatformWindowWayland(title, width, height, nullptr) {}

CtPlatformWindowWayland::CtPlatformWindowWayland(const char* title, int width,
                                                 int height,
                                                 void* sharedDisplay)
    : m_width(width > 0 ? width : 1), m_height(height > 0 ? height : 1),
      m_pendingWidth(width > 0 ? width : 1),
      m_pendingHeight(height > 0 ? height : 1) {
    static std::atomic<std::uint64_t> s_generation{0};
    m_nativeHandle.m_generation =
        s_generation.fetch_add(1, std::memory_order_relaxed) + 1u;
    if (!initializeNative(title, sharedDisplay))
        releaseNative();
}

CtPlatformWindowWayland::~CtPlatformWindowWayland() {
    // D9: deactivate + detach BEFORE releasing any native object.
    if (m_eventSource) {
        m_eventSource->deactivate();
        if (auto* loop = crisp::event::CtEventLoop::current())
            loop->detachSource(m_eventSource);
    }
    // Destroy the source (releasing borrowed pointer/keyboard proxies) before
    // releaseNative() destroys the owning seat and display.
    m_inputSource.reset();
    m_eventSource.reset();
    releaseNative();
}

bool CtPlatformWindowWayland::initializeNative(const char* title,
                                               void* sharedDisplay) noexcept {
#ifdef CRISP_UI_WAYLAND
    m_ownsDisplay = (sharedDisplay == nullptr);
    const bool connected = m_ownsDisplay
        ? wayland::connectWayland(&m_connection)
        : wayland::connectWaylandOn(sharedDisplay, &m_connection);
    if (!connected)
        return false;
    if (m_connection.m_xdgWmBase == nullptr) {
        releaseConnection();
        return false;
    }

    if (!createSurfaceObjects()) {
        releaseConnection();
        return false;
    }
    m_display = m_connection.m_display;
    m_nativeHandle.m_display = m_display;
    m_nativeHandle.m_surface = m_surface;

    wayland::setXdgToplevelTitle(m_xdgToplevel, title);
    m_xdgListenerState.m_userData = this;
    m_xdgListenerState.m_onWmBasePing = &handleWmBasePing;
    m_xdgListenerState.m_onSurfaceConfigure = &handleSurfaceConfigure;
    m_xdgListenerState.m_onToplevelConfigure = &handleToplevelConfigure;
    m_xdgListenerState.m_onToplevelClose = &handleToplevelClose;
    if (!wayland::attachXdgListeners(m_connection.m_xdgWmBase, m_xdgSurface,
                                     m_xdgToplevel, &m_xdgListenerState)) {
        releaseNative();
        return false;
    }

    // W-UI3: create the input source after all native objects exist. Failure
    // is non-fatal for the window (input degrades, surface still works).
    (void)initializeEventSource();

    wl_surface_commit(static_cast<wl_surface*>(m_surface));
    return true;
#else
    (void)title;
    (void)sharedDisplay;
    return false;
#endif // CRISP_UI_WAYLAND
}

bool CtPlatformWindowWayland::createSurfaceObjects() noexcept {
#ifdef CRISP_UI_WAYLAND
    auto* compositor = static_cast<wl_compositor*>(m_connection.m_compositor);
    auto* surface = wl_compositor_create_surface(compositor);
    if (surface == nullptr)
        return false;
    void* xdgSurface = wayland::createXdgSurface(m_connection.m_xdgWmBase,
                                                 surface);
    if (xdgSurface == nullptr) {
        wl_surface_destroy(surface);
        return false;
    }
    void* xdgToplevel = wayland::createXdgToplevel(xdgSurface);
    if (xdgToplevel == nullptr) {
        wayland::destroyXdgSurface(xdgSurface);
        wl_surface_destroy(surface);
        return false;
    }
    m_surface = surface;
    m_xdgSurface = xdgSurface;
    m_xdgToplevel = xdgToplevel;
    return true;
#else
    return false;
#endif // CRISP_UI_WAYLAND
}

bool CtPlatformWindowWayland::initializeEventSource() noexcept {
#ifdef CRISP_UI_WAYLAND
    void* pointer = nullptr;
    void* keyboard = nullptr;
    if (!acquireWaylandInputObjects(m_connection.m_seat, &pointer, &keyboard))
        return false;

    wayland::CtWaylandBindings bindings{};
    bindings.m_seat = m_connection.m_seat;
    bindings.m_pointer = pointer;
    bindings.m_keyboard = keyboard;
    bindings.m_xdgSurface = m_xdgSurface;
    bindings.m_xdgToplevel = m_xdgToplevel;

    auto source =
        std::make_shared<CtWaylandEventSource<CtUiEventSet>>(m_display,
                                                             bindings);
    if (!source->attachNativeListeners()) {
        // `source` owns the bindings; its destructor releases the borrowed
        // proxies. Releasing here as well would double-destroy them.
        return false;
    }
    source->setConfigureHandler(this, &applyConfigureThunk);
    m_inputSource = source;
    m_eventSource = source;
    return true;
#else
    // Logic-only builds keep the degraded contract: no native source.
    return false;
#endif // CRISP_UI_WAYLAND
}

void CtPlatformWindowWayland::applyConfigureThunk(
    void* data, std::uint32_t serial, int width, int height) noexcept {
    auto* self = static_cast<CtPlatformWindowWayland*>(data);
    if (self != nullptr)
        self->applyConfigure(serial, width, height);
}

void CtPlatformWindowWayland::releaseConnection() noexcept {
#ifdef CRISP_UI_WAYLAND
    if (m_ownsDisplay)
        wayland::disconnectWayland(m_connection);
    else
        wayland::releaseWaylandGlobals(m_connection);
#endif
}

void CtPlatformWindowWayland::releaseNative() noexcept {
    // D9/D3: deactivate already happened; send all xdg destroy requests
    // before releasing the lazy EGL window and the wl_surface.
    wayland::destroyXdgToplevel(m_xdgToplevel);
    wayland::destroyXdgSurface(m_xdgSurface);
    wayland::destroyXdgWmBase(m_connection.m_xdgWmBase);
    m_xdgToplevel = nullptr;
    m_xdgSurface = nullptr;
    m_connection.m_xdgWmBase = nullptr;
    destroyEglWindow();

#ifdef CRISP_UI_WAYLAND
    if (m_surface != nullptr)
        wl_surface_destroy(static_cast<wl_surface*>(m_surface));
    releaseConnection();
#endif // CRISP_UI_WAYLAND
    m_surface = nullptr;
    m_display = nullptr;
    m_nativeHandle.m_display = nullptr;
    m_nativeHandle.m_surface = nullptr;
}

CtSize CtPlatformWindowWayland::surfaceSize() const noexcept {
    return CtSize{m_width, m_height};
}

void CtPlatformWindowWayland::show() {
    if (m_surface == nullptr)
        return;
    m_visible = true;
#ifdef CRISP_UI_WAYLAND
    if (!m_nativeCallsDisabledForTest) {
        wl_surface_attach(static_cast<wl_surface*>(m_surface), nullptr, 0, 0);
        wl_surface_commit(static_cast<wl_surface*>(m_surface));
    }
#endif // CRISP_UI_WAYLAND
}

void CtPlatformWindowWayland::hide() noexcept {
    if (m_surface == nullptr) {
        m_visible = false;
        return;
    }
    m_visible = false;
#ifdef CRISP_UI_WAYLAND
    if (!m_nativeCallsDisabledForTest) {
        wl_surface_attach(static_cast<wl_surface*>(m_surface), nullptr, 0, 0);
        wl_surface_commit(static_cast<wl_surface*>(m_surface));
    }
#endif // CRISP_UI_WAYLAND
    // The EGL window and generation are intentionally preserved.
}

std::shared_ptr<crisp::event::CtEventSource>
CtPlatformWindowWayland::eventSource() {
    return m_eventSource;
}

bool CtPlatformWindowWayland::isNull() const noexcept {
    return m_display == nullptr || m_surface == nullptr ||
           m_xdgSurface == nullptr || m_xdgToplevel == nullptr;
}

bool CtPlatformWindowWayland::closeRequested() const noexcept {
    // The source owns the close state once configured; fall back to the
    // locally observed flag in logic-only builds where no source exists.
    return m_inputSource ? m_inputSource->closeRequested() : m_closeRequested;
}

bool CtPlatformWindowWayland::isActive() const noexcept {
    return m_inputSource ? m_inputSource->isActive() : m_activated;
}

void* CtPlatformWindowWayland::nativeDisplay() const noexcept {
    return m_display;
}

const crisp::platform::CtWaylandWindowHandle*
CtPlatformWindowWayland::nativeHandle() const noexcept {
    return &m_nativeHandle;
}

void CtPlatformWindowWayland::resize(int width, int height) noexcept {
    m_pendingWidth = width > 0 ? width : 1;
    m_pendingHeight = height > 0 ? height : 1;
}

void CtPlatformWindowWayland::applyConfigure(std::uint32_t serial, int width,
                                             int height) noexcept {
    if (width > 0)
        m_width = width;
    if (height > 0)
        m_height = height;

    recordCall(CtWaylandWindowOp::kAckConfigure);
#ifdef CRISP_UI_WAYLAND
    if (!m_nativeCallsDisabledForTest && m_xdgSurface != nullptr)
        wayland::ackXdgConfigure(m_xdgSurface, serial);
#else
    (void)serial;
#endif // CRISP_UI_WAYLAND

    recordCall(CtWaylandWindowOp::kEglResize);
#ifdef CRISP_UI_WAYLAND
    if (!m_nativeCallsDisabledForTest &&
        m_nativeHandle.m_eglWindow != nullptr) {
        auto* eglWindow =
            static_cast<wl_egl_window*>(m_nativeHandle.m_eglWindow);
        wl_egl_window_resize(eglWindow, m_width, m_height, 0, 0);
    }
#endif // CRISP_UI_WAYLAND

    recordCall(CtWaylandWindowOp::kCommit);
#ifdef CRISP_UI_WAYLAND
    if (!m_nativeCallsDisabledForTest && m_surface != nullptr)
        wl_surface_commit(static_cast<wl_surface*>(m_surface));
#endif // CRISP_UI_WAYLAND
}

bool CtPlatformWindowWayland::ensureEglWindow() noexcept {
#ifdef CRISP_UI_WAYLAND
    if (m_nativeHandle.m_eglWindow != nullptr)
        return true;
    if (m_nativeCallsDisabledForTest || m_surface == nullptr)
        return false;
    m_nativeHandle.m_eglWindow = wl_egl_window_create(
        static_cast<wl_surface*>(m_surface), m_width, m_height);
    return m_nativeHandle.m_eglWindow != nullptr;
#else
    return false;
#endif // CRISP_UI_WAYLAND
}

void CtPlatformWindowWayland::destroyEglWindow() noexcept {
#ifdef CRISP_UI_WAYLAND
    if (m_nativeHandle.m_eglWindow != nullptr) {
        wl_egl_window_destroy(
            static_cast<wl_egl_window*>(m_nativeHandle.m_eglWindow));
    }
#endif // CRISP_UI_WAYLAND
    m_nativeHandle.m_eglWindow = nullptr;
}

const CtWaylandWindowCallLog*
CtPlatformWindowWayland::callLogForTest() const noexcept {
    return &m_callLog;
}

void CtPlatformWindowWayland::clearCallLogForTest() noexcept {
    m_callLog = CtWaylandWindowCallLog{};
}

void CtPlatformWindowWayland::setNativeCallsDisabledForTest(
    bool disabled) noexcept {
    m_nativeCallsDisabledForTest = disabled;
}

void CtPlatformWindowWayland::recordCall(CtWaylandWindowOp op) noexcept {
    m_callLog.push(op);
}

void CtPlatformWindowWayland::enqueueToSource(
    const wayland::CtWaylandMsg& msg) noexcept {
    if (m_inputSource)
        m_inputSource->enqueueNativeMessage(msg);
}

void CtPlatformWindowWayland::handleWmBasePing(void*, std::uint32_t) noexcept {}

void CtPlatformWindowWayland::handleSurfaceConfigure(
    void* data, std::uint32_t serial) noexcept {
    auto* self = static_cast<CtPlatformWindowWayland*>(data);
    if (self == nullptr)
        return;
    if (self->m_inputSource == nullptr) {
        // Input degraded (no seat pointer/keyboard): the surface must still
        // ack + resize + commit or it can never map. Fall back to the direct
        // W-UI2 configure path in that case.
        self->m_activated = self->m_pendingActivated; // keep isActive() honest
        self->applyConfigure(serial, self->m_pendingWidth,
                             self->m_pendingHeight);
        return;
    }
    // Callbacks only enqueue. The configure is applied by the source's
    // configure handler during poll() (D8/D9 ordering).
    wayland::CtWaylandMsg msg;
    msg.type = wayland::CtWaylandMsgType::kConfigure;
    msg.serial = serial;
    msg.x = self->m_pendingWidth;
    msg.y = self->m_pendingHeight;
    msg.state = self->m_pendingActivated ? 1u : 0u;
    self->enqueueToSource(msg);
}

void CtPlatformWindowWayland::handleToplevelConfigure(
    void* data, int width, int height, const std::uint32_t* states,
    std::size_t stateCount) noexcept {
    auto* self = static_cast<CtPlatformWindowWayland*>(data);
    if (self == nullptr)
        return;
    self->m_pendingWidth = width > 0 ? width : self->m_width;
    self->m_pendingHeight = height > 0 ? height : self->m_height;
    self->m_pendingActivated = false;
    for (std::size_t i = 0; i < stateCount; ++i) {
        if (states[i] == kXdgToplevelStateActivated)
            self->m_pendingActivated = true;
    }
}

void CtPlatformWindowWayland::handleToplevelClose(void* data) noexcept {
    auto* self = static_cast<CtPlatformWindowWayland*>(data);
    if (self == nullptr)
        return;
    self->m_closeRequested = true;
    wayland::CtWaylandMsg msg;
    msg.type = wayland::CtWaylandMsgType::kClose;
    self->enqueueToSource(msg);
}

} // namespace crisp::ui
