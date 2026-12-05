// ct_x11_types.cpp - X11 time conversion (B-UI1). No Xlib dependency.

#include "ct_x11_types.h"

#ifdef CRISP_UI_X11

namespace crisp::ui::x11 {

std::chrono::steady_clock::time_point
convertX11Time(const CtX11TimeAnchor& anchor, std::uint32_t eventTime) noexcept {
    constexpr std::uint64_t kWrap = 0x1'0000'0000ULL;
    // Wrap detection happens ONCE in the event source before this call.
    // The anchor's serverMs is the fixed base captured at activation; only
    // the event side advances by m_epoch * 2^32.
    const std::uint64_t unwrapped =
        static_cast<std::uint64_t>(eventTime) +
        static_cast<std::uint64_t>(anchor.m_epoch) * kWrap;
    const std::uint64_t base = static_cast<std::uint64_t>(anchor.m_serverMs);
    const std::int64_t deltaMs =
        static_cast<std::int64_t>(unwrapped) - static_cast<std::int64_t>(base);
    return anchor.m_steady + std::chrono::milliseconds(deltaMs);
}

} // namespace crisp::ui::x11

#endif // CRISP_UI_X11
