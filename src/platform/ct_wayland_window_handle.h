#pragma once

// ct_wayland_window_handle.h - platform-neutral carrier for Wayland windows.
// No libwayland type appears here. The UI owns the instance; the RHI borrows it.

#include <cstdint>

namespace crisp::platform {

constexpr std::uint64_t kWaylandWindowHandleMagic = 0x43525759314E4421ULL;

/// Borrowed native-window identity shared by the Wayland UI platform and the
/// EGL window-present backend. The owner is CtPlatformWindowWayland; consumers
/// must not free, mutate, or keep the pointer after the window is destroyed.
struct CtWaylandWindowHandle final {
    std::uint64_t m_magic = kWaylandWindowHandleMagic;
    std::uint64_t m_generation = 0; ///< process-wide atomic; detects reuse
    void* m_display = nullptr;      ///< borrowed wl_display*
    void* m_surface = nullptr;      ///< borrowed wl_surface*
    void* m_eglWindow = nullptr;    ///< borrowed wl_egl_window*, lazy
};

/// Validate a borrowed handle before any field is consumed. Pseudo handles
/// such as 0x1 or 0x1234 are rejected before m_magic is read.
bool isValidWaylandWindowHandle(const void* handle) noexcept;

} // namespace crisp::platform
