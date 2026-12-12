#pragma once

// ct_time_anchor.h - shared 32-bit platform time anchor (W-UI1).
// Portable: no X11, Wayland, or Qt header is exposed. Both X11 and Wayland
// platform sources own one anchor and call the same helpers.

#include <chrono>
#include <cstdint>

namespace crisp::ui::platform {

/// Shared 32-bit platform time anchor. The epoch counts true low-32-bit wraps
/// detected by notePlatformTime(). Owned by the platform event source.
/// X11's former m_serverMs field maps 1:1 onto m_platformMs.
struct CtPlatformTimeAnchor final {
    std::chrono::steady_clock::time_point m_steady{}; ///< steady instant at anchor
    std::uint32_t m_platformMs = 0;      ///< first observed platform timestamp (ms)
    std::uint32_t m_epoch = 0;           ///< number of 2^32 wraps
    std::uint32_t m_lastPlatformMs = 0;  ///< last timestamped event; ALWAYS updated
    bool m_anchored = false;             ///< true forever after the first event
};

/// Establish or advance a shared time anchor. A wrap is counted only when
/// eventMs < last and (last - eventMs) > 2^31; equality is NOT a wrap.
/// Every call unconditionally writes m_lastPlatformMs = eventMs (including 0).
/// m_anchored is set on the first call and stays true. Allocation-free; UI thread.
void notePlatformTime(CtPlatformTimeAnchor& anchor,
                      std::uint32_t eventMs) noexcept;

/// Convert a 32-bit platform timestamp to steady_clock. The anchor base does
/// NOT include the epoch: offset = m_steady - ms(m_platformMs);
/// ts = offset + ms(eventMs + m_epoch * 2^32). Allocation-free.
std::chrono::steady_clock::time_point
convertPlatformTime(const CtPlatformTimeAnchor& anchor,
                    std::uint32_t eventMs) noexcept;

/// Test-only anchor injection; avoids a real compositor/server roundtrip.
void setTimeAnchorForTest(CtPlatformTimeAnchor& anchor,
                          std::chrono::steady_clock::time_point steady,
                          std::uint32_t platformMs) noexcept;

} // namespace crisp::ui::platform
