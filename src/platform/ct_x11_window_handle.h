#pragma once

// ct_x11_window_handle.h - platform-neutral carrier for X11 native windows.
// No Xlib type appears here. UI owns the instance; RHI only borrows it.

#include <cstdint>

namespace crisp::platform {

constexpr std::uint64_t kX11WindowHandleMagic = 0x43525831314E4421ULL;

/// Borrowed native-window identity shared by the X11 UI platform and the EGL
/// window-present backend. The owner is CtPlatformWindowX11; consumers must
/// not free, mutate, or keep the pointer after the window is destroyed.
struct CtX11WindowHandle final {
    std::uint64_t m_magic = kX11WindowHandleMagic;
    std::uint64_t m_generation = 0;
    void* m_display = nullptr;
    std::uintptr_t m_window = 0;
};

} // namespace crisp::platform
