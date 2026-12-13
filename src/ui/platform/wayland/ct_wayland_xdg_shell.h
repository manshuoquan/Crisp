#pragma once

// ct_wayland_xdg_shell.h - hand-written xdg-shell v6 interface tables.
// No libwayland type is exposed through this header. Native helper functions
// are declared here with opaque void* handles for the owning window TU.

#include <cstddef>
#include <cstdint>

namespace crisp::ui::wayland {

/// Portable mirror of one wl_message slot. The destructor flag records how
/// the owning module sends the wire destroy request; it is not a wire field.
struct CtXdgMessageInfo final {
    const char* m_name = nullptr;
    const char* m_signature = nullptr;
    bool m_isDestructor = false;
};

/// Portable mirror of one wl_interface table for table-content tests.
struct CtXdgInterfaceInfo final {
    const char* m_name = nullptr;
    int m_version = 0;
    const CtXdgMessageInfo* m_requests = nullptr;
    std::size_t m_requestCount = 0;
    const CtXdgMessageInfo* m_events = nullptr;
    std::size_t m_eventCount = 0;
};

constexpr std::size_t kXdgWmBaseDestroyOpcode = 0u;
constexpr std::size_t kXdgSurfaceDestroyOpcode = 0u;
constexpr std::size_t kXdgSurfaceGetPopupOpcode = 2u;
constexpr std::size_t kXdgToplevelDestroyOpcode = 13u;

/// Access the hand-written, portable table mirrors used by logic tests.
const CtXdgInterfaceInfo& xdgWmBaseInterfaceInfo() noexcept;
const CtXdgInterfaceInfo& xdgSurfaceInterfaceInfo() noexcept;
const CtXdgInterfaceInfo& xdgToplevelInterfaceInfo() noexcept;

/// Access the table mirror derived from the actual native wl_interface data
/// when CRISP_UI_WAYLAND is active; otherwise these equal the portable mirrors.
/// Logic tests assert these views so native table drift is detected.
const CtXdgInterfaceInfo& xdgWmBaseWireInterfaceInfo() noexcept;
const CtXdgInterfaceInfo& xdgSurfaceWireInterfaceInfo() noexcept;
const CtXdgInterfaceInfo& xdgToplevelWireInterfaceInfo() noexcept;

/// Opaque pointer to the native wl_interface for xdg_wm_base registry binding.
/// Returns nullptr when CRISP_UI_WAYLAND is not compiled in.
const void* xdgWmBaseNativeInterface() noexcept;

/// Native call adapters. Every pointer is borrowed from the owning window.
/// All return false/nullptr when CRISP_UI_WAYLAND is not compiled in.
void* createXdgSurface(void* wmBase, void* surface) noexcept;
void* createXdgToplevel(void* xdgSurface) noexcept;
void setXdgToplevelTitle(void* xdgToplevel, const char* title) noexcept;
void ackXdgConfigure(void* xdgSurface, std::uint32_t serial) noexcept;
void pongXdgWmBase(void* wmBase, std::uint32_t serial) noexcept;
void destroyXdgToplevel(void* xdgToplevel) noexcept;
void destroyXdgSurface(void* xdgSurface) noexcept;
void destroyXdgWmBase(void* wmBase) noexcept;

/// Portable listener callback bundle. Native listener adapters translate the
/// wire events into these value-semantic callbacks on the UI thread.
struct CtXdgListenerState final {
    void* m_userData = nullptr;
    void (*m_onWmBasePing)(void* data, std::uint32_t serial) = nullptr;
    void (*m_onSurfaceConfigure)(void* data, std::uint32_t serial) = nullptr;
    void (*m_onToplevelConfigure)(void* data, int width, int height,
                                  const std::uint32_t* states,
                                  std::size_t stateCount) = nullptr;
    void (*m_onToplevelClose)(void* data) = nullptr;
};

/// Attach all three xdg listeners. `state` must outlive the proxies.
bool attachXdgListeners(void* wmBase, void* xdgSurface, void* xdgToplevel,
                        CtXdgListenerState* state) noexcept;

} // namespace crisp::ui::wayland
