// ct_x11_types.cpp - X11 time conversion (B-UI1). No Xlib dependency.

#include "ct_x11_types.h"

#ifdef CRISP_UI_X11

namespace crisp::ui::x11 {

std::chrono::steady_clock::time_point
convertX11Time(const CtX11TimeAnchor& anchor, std::uint32_t eventTime) noexcept {
    // Thin X11-facing name for the shared conversion; the epoch is applied
    // on the event side only, exactly as before the anchor migration.
    return crisp::ui::platform::convertPlatformTime(anchor, eventTime);
}

} // namespace crisp::ui::x11

#endif // CRISP_UI_X11
