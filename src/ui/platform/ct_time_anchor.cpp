// ct_time_anchor.cpp - shared 32-bit platform time anchor (W-UI1).
// Portable TU: no X11/Wayland/Qt header and no heap allocation.

#include "ct_time_anchor.h"

namespace crisp::ui::platform {

void notePlatformTime(CtPlatformTimeAnchor& anchor,
                      std::uint32_t eventMs) noexcept {
    if (!anchor.m_anchored) {
        anchor.m_steady = std::chrono::steady_clock::now();
        anchor.m_platformMs = eventMs;
        anchor.m_epoch = 0;
        anchor.m_lastPlatformMs = eventMs;
        anchor.m_anchored = true;
        return;
    }
    if (eventMs < anchor.m_lastPlatformMs &&
        (anchor.m_lastPlatformMs - eventMs) > 0x8000'0000u)
        ++anchor.m_epoch;
    anchor.m_lastPlatformMs = eventMs;
}

std::chrono::steady_clock::time_point
convertPlatformTime(const CtPlatformTimeAnchor& anchor,
                    std::uint32_t eventMs) noexcept {
    constexpr std::uint64_t kWrap = 0x1'0000'0000ULL;
    const std::uint64_t unwrapped =
        static_cast<std::uint64_t>(eventMs) +
        static_cast<std::uint64_t>(anchor.m_epoch) * kWrap;
    const auto offset = anchor.m_steady -
        std::chrono::milliseconds(anchor.m_platformMs);
    return offset + std::chrono::milliseconds(
        static_cast<std::int64_t>(unwrapped));
}

void setTimeAnchorForTest(CtPlatformTimeAnchor& anchor,
                          std::chrono::steady_clock::time_point steady,
                          std::uint32_t platformMs) noexcept {
    anchor.m_steady = steady;
    anchor.m_platformMs = platformMs;
    anchor.m_epoch = 0;
    anchor.m_lastPlatformMs = platformMs;
    anchor.m_anchored = true;
}

} // namespace crisp::ui::platform
