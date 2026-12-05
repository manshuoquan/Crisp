#pragma once

// ct_x11_types.h - X11 platform message carrier (B-UI1).
// Pure value semantics: no Xlib types are exposed to common UI code.

#ifdef CRISP_UI_X11

#include <chrono>
#include <cstddef>
#include <cstdint>

namespace crisp::ui::x11 {

/// Normalized X11 event kinds used by the platform mapper. Values mirror
/// the X11 event numbers so the event-source TU needs no lookup table.
enum class CtX11MsgType : std::uint8_t {
    kKeyPress = 2,
    kKeyRelease = 3,
    kButtonPress = 4,
    kButtonRelease = 5,
    kMotionNotify = 6,
    kConfigureNotify = 22,
    kPropertyNotify = 28,
    kDeleteRequest = 33, // ClientMessage(WM_DELETE_WINDOW)
    kOther = 255,
};

/// Server-time anchor: an X server Time value paired with the steady_clock
/// instant observed when the value was acquired. `m_epoch` counts 32-bit wraps.
struct CtX11TimeAnchor {
    std::chrono::steady_clock::time_point m_steady{};
    std::uint32_t m_serverMs = 0;
    std::uint32_t m_epoch = 0;
    std::uint32_t m_lastServerMs = 0;
};

/// Portable X11 message: Adopted by the event source from XEvent, consumed by
/// mapX11Mouse/mapX11Key. All coordinates are widget-local integers.
struct CtX11Msg {
    CtX11MsgType type = CtX11MsgType::kOther;
    std::uint32_t time = 0;  ///< X server boot-relative milliseconds
    int x = 0;
    int y = 0;
    unsigned int state = 0; ///< X11 state mask (button + modifier bits)
    std::uint32_t keySym = 0; ///< KeySym from XLookupKeysym(index 0)
    unsigned int button = 0;  ///< X11 Button1/2/3 number
};

/// Convert an X server time into steady_clock using the acquired anchor.
std::chrono::steady_clock::time_point
convertX11Time(const CtX11TimeAnchor& anchor, std::uint32_t eventTime) noexcept;

/// Native helpers implemented in ct_x11_event_source.cpp (Xlib-only TU).
/// Activation may observe unrelated events; they are cached in `cache` for
/// the first poll() and never copied with heap allocation.
bool x11AcquireTimeAnchor(void* display, std::uintptr_t window,
                          CtX11TimeAnchor* anchor, CtX11Msg* cache,
                          std::size_t capacity, std::size_t* count,
                          std::size_t* dropped) noexcept;
bool x11NextMessage(void* display, std::uintptr_t window,
                    CtX11Msg* out) noexcept;
bool x11GetWindowSize(void* display, std::uintptr_t window,
                      int* outWidth, int* outHeight) noexcept;

} // namespace crisp::ui::x11

#endif // CRISP_UI_X11
