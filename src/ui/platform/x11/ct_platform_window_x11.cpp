// ct_platform_window_x11.cpp - native X11 CtPlatformWindow (B-UI1).
// Owns Display*/Window with RAII; the event source borrows both handles.

#include "ct_platform_window_x11.h"

#ifdef CRISP_UI_X11

#include <X11/Xlib.h>

#include <atomic>
#include <utility>

#include "../../../event/ct_event_loop.h"
#include "ct_x11_types.h"

namespace crisp::ui {

CtPlatformWindowX11::CtPlatformWindowX11(const char* title, int width,
                                         int height) {
    Display* display = XOpenDisplay(nullptr);
    if (display == nullptr)
        return;
    Window window =
        XCreateSimpleWindow(display, DefaultRootWindow(display), 0, 0,
                            width > 0 ? width : 1, height > 0 ? height : 1,
                            0, BlackPixel(display, DefaultScreen(display)),
                            WhitePixel(display, DefaultScreen(display)));
    if (window == None) {
        XCloseDisplay(display);
        return;
    }

    constexpr long kMask = PropertyChangeMask | StructureNotifyMask |
                           ExposureMask | ButtonPressMask |
                           ButtonReleaseMask | PointerMotionMask |
                           KeyPressMask | KeyReleaseMask;
    XSelectInput(display, window, kMask);
    Atom deleteAtom = XInternAtom(display, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(display, window, &deleteAtom, 1);
    if (title != nullptr)
        XStoreName(display, window, title);

    static std::atomic<std::uint64_t> s_generation{0};
    m_display = display;
    m_window = static_cast<std::uintptr_t>(window);
    m_nativeHandle.m_generation =
        s_generation.fetch_add(1, std::memory_order_relaxed) + 1;
    m_nativeHandle.m_display = m_display;
    m_nativeHandle.m_window = m_window;
    m_eventSource =
        std::make_shared<CtX11EventSource<CtUiEventSet>>(m_display, m_window);
}

CtPlatformWindowX11::~CtPlatformWindowX11() {
    // D11/MUST-6: deactivate + detach BEFORE releasing native resources.
    if (m_eventSource) {
        m_eventSource->deactivate();
        if (auto* loop = crisp::event::CtEventLoop::current())
            loop->detachSource(m_eventSource);
    }
    if (m_display != nullptr && m_window != 0) {
        XDestroyWindow(static_cast<Display*>(m_display),
                       static_cast<Window>(m_window));
    }
    if (m_display != nullptr)
        XCloseDisplay(static_cast<Display*>(m_display));
}

CtSize CtPlatformWindowX11::surfaceSize() const noexcept {
    int width = 0;
    int height = 0;
    if (!x11::x11GetWindowSize(m_display, m_window, &width, &height))
        return CtSize{};
    return CtSize{width, height};
}

void CtPlatformWindowX11::show() {
    if (m_display == nullptr || m_window == 0)
        return;
    XMapWindow(static_cast<Display*>(m_display),
               static_cast<Window>(m_window));
    XFlush(static_cast<Display*>(m_display));
}

void CtPlatformWindowX11::hide() noexcept {
    if (m_display == nullptr || m_window == 0)
        return;
    XUnmapWindow(static_cast<Display*>(m_display),
                 static_cast<Window>(m_window));
    XFlush(static_cast<Display*>(m_display));
}

void CtPlatformWindowX11::resize(int width, int height) noexcept {
    if (m_display == nullptr || m_window == 0)
        return;
    Display* display = static_cast<Display*>(m_display);
    XResizeWindow(display, static_cast<Window>(m_window),
                  width > 0 ? static_cast<unsigned int>(width) : 1u,
                  height > 0 ? static_cast<unsigned int>(height) : 1u);
    XSync(display, False);
}

std::shared_ptr<crisp::event::CtEventSource>
CtPlatformWindowX11::eventSource() {
    return m_eventSource;
}

bool CtPlatformWindowX11::closeRequested() const noexcept {
    return m_eventSource && m_eventSource->closeRequested();
}

} // namespace crisp::ui

#endif // CRISP_UI_X11
