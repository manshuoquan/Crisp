// ct_x11_event_source.cpp - Xlib-only helpers + explicit template instantiation.
// The public event-source template never includes Xlib (B-UI1).

#include "ct_x11_event_source.h"

#ifdef CRISP_UI_X11

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <cstring>

namespace crisp::ui::x11 {
namespace {

/// Fill key-message fields. XLookupKeysym takes a non-const XKeyEvent*
/// although it only reads; XEvent is a local value, so the cast is safe.
void fillKeyMessage(const XEvent& ev, CtX11Msg& out) noexcept {
    out.time = ev.xkey.time;
    out.x = ev.xkey.x;
    out.y = ev.xkey.y;
    out.state = ev.xkey.state;
    out.keySym = static_cast<std::uint32_t>(
        XLookupKeysym(const_cast<XKeyEvent*>(&ev.xkey), 0));
}

/// Fill pointer-message fields; X11 coordinates are already widget-local.
void fillPointerMessage(const XEvent& ev, CtX11Msg& out) noexcept {
    if (ev.type == MotionNotify) {
        out.type = CtX11MsgType::kMotionNotify;
        out.time = ev.xmotion.time;
        out.x = ev.xmotion.x;
        out.y = ev.xmotion.y;
        out.state = ev.xmotion.state;
        return;
    }
    out.type = (ev.type == ButtonPress) ? CtX11MsgType::kButtonPress
                                        : CtX11MsgType::kButtonRelease;
    out.time = ev.xbutton.time;
    out.x = ev.xbutton.x;
    out.y = ev.xbutton.y;
    out.state = ev.xbutton.state;
    out.button = ev.xbutton.button;
}

/// Fill notify/client-message fields.
void fillNotifyMessage(const XEvent& ev, CtX11Msg& out) noexcept {
    switch (ev.type) {
    case ConfigureNotify:
        out.type = CtX11MsgType::kConfigureNotify;
        out.x = ev.xconfigure.width;
        out.y = ev.xconfigure.height;
        break;
    case PropertyNotify:
        out.type = CtX11MsgType::kPropertyNotify;
        out.time = ev.xproperty.time;
        break;
    case ClientMessage: {
        const Atom deleteAtom =
            XInternAtom(ev.xclient.display, "WM_DELETE_WINDOW", True);
        out.type = (deleteAtom != None &&
                    ev.xclient.message_type == deleteAtom)
                       ? CtX11MsgType::kDeleteRequest
                       : CtX11MsgType::kOther;
        // XClientMessageEvent carries no server time in X11; the clip's
        // time field is message data, not a timestamp.
        out.time = 0;
        break;
    }
    default:
        out.type = CtX11MsgType::kOther;
        break;
    }
}

/// Convert one XEvent into the portable carrier.
CtX11Msg toCtMessage(const XEvent& ev) noexcept {
    CtX11Msg out;
    switch (ev.type) {
    case KeyPress:
    case KeyRelease:
        out.type = (ev.type == KeyPress) ? CtX11MsgType::kKeyPress
                                         : CtX11MsgType::kKeyRelease;
        fillKeyMessage(ev, out);
        break;
    case ButtonPress:
    case ButtonRelease:
    case MotionNotify:
        fillPointerMessage(ev, out);
        break;
    default:
        fillNotifyMessage(ev, out);
        break;
    }
    return out;
}

/// Cache an unrelated event observed during activation (bounded, no alloc).
void cacheMessage(const CtX11Msg& msg, CtX11Msg* cache, std::size_t capacity,
                  std::size_t* count, std::size_t* dropped) noexcept {
    if (cache != nullptr && *count < capacity)
        cache[(*count)++] = msg;
    else
        ++(*dropped);
}

} // namespace

bool x11NextMessage(void* display, std::uintptr_t window,
                    CtX11Msg* out) noexcept {
    if (display == nullptr || out == nullptr)
        return false;
    auto* d = static_cast<Display*>(display);
    // This platform owns a single top-level window. Events for other windows
    // are consumed here (X11 has no peek-by-window) and never reach the UI;
    // that is an explicit single-window contract, not a silent per-tick stop.
    while (XPending(d) > 0) {
        XEvent ev{};
        XNextEvent(d, &ev);
        if (window != 0 && ev.xany.window != static_cast<Window>(window))
            continue;
        *out = toCtMessage(ev);
        return true;
    }
    return false;
}

bool x11AcquireTimeAnchor(void* display, std::uintptr_t window,
                          CtX11TimeAnchor* anchor, CtX11Msg* cache,
                          std::size_t capacity, std::size_t* count,
                          std::size_t* dropped) noexcept {
    if (display == nullptr || window == 0 || anchor == nullptr ||
        count == nullptr || dropped == nullptr)
        return false;
    auto* d = static_cast<Display*>(display);
    const Atom atom = XInternAtom(d, "CRISP_X11_SERVER_TIME", False);
    unsigned long value = static_cast<unsigned long>(atom);
    XChangeProperty(d, static_cast<Window>(window), atom, XA_ATOM, 32,
                    PropModeReplace, reinterpret_cast<unsigned char*>(&value),
                    1);
    XSync(d, False); // activation only: flush and wait for the server echo

    for (int i = 0; i < 128 && XPending(d) > 0; ++i) {
        XEvent ev{};
        XNextEvent(d, &ev);
        if (ev.type == PropertyNotify && ev.xproperty.atom == atom &&
            ev.xproperty.state == PropertyNewValue) {
            anchor->m_steady = std::chrono::steady_clock::now();
            anchor->m_platformMs = ev.xproperty.time;
            anchor->m_lastPlatformMs = ev.xproperty.time;
            anchor->m_epoch = 0;
            anchor->m_anchored = true;
            return true;
        }
        cacheMessage(toCtMessage(ev), cache, capacity, count, dropped);
    }
    return false;
}

bool x11GetWindowSize(void* display, std::uintptr_t window,
                      int* outWidth, int* outHeight) noexcept {
    if (display == nullptr || window == 0 || outWidth == nullptr ||
        outHeight == nullptr)
        return false;
    Window root = None;
    int x = 0;
    int y = 0;
    unsigned int width = 0;
    unsigned int height = 0;
    unsigned int border = 0;
    unsigned int depth = 0;
    if (XGetGeometry(static_cast<Display*>(display),
                     static_cast<Window>(window), &root, &x, &y, &width,
                     &height, &border, &depth) == False)
        return false;
    *outWidth = static_cast<int>(width);
    *outHeight = static_cast<int>(height);
    return true;
}

} // namespace crisp::ui::x11

namespace crisp::ui {

// Emit the template vtable/out-of-line members (MUST-2 precedent).
template class CtX11EventSource<CtUiEventSet>;

} // namespace crisp::ui

#endif // CRISP_UI_X11
