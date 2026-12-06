#pragma once

// ct_platform_window_x11.h - native X11 CtPlatformWindow (B-UI1).
// No Xlib type appears in this header; Display*/Window are kept opaque.

#ifdef CRISP_UI_X11

#include <cstdint>
#include <memory>

#include "../../../event/ct_event_source.h"
#include "../../ct_platform_window.h"
#include "platform/ct_x11_window_handle.h"
#include "ct_x11_event_source.h"

namespace crisp::ui {

/// X11 window owner. The source borrows the display/window; destruction
/// follows D11: deactivate -> detach -> XDestroyWindow -> XCloseDisplay.
class CtPlatformWindowX11 final : public CtPlatformWindow {
public:
    CtPlatformWindowX11(const char* title, int width, int height);
    ~CtPlatformWindowX11() override;

    CtPlatformWindowX11(const CtPlatformWindowX11&) = delete;
    CtPlatformWindowX11& operator=(const CtPlatformWindowX11&) = delete;

    CtSize surfaceSize() const noexcept override;
    void show() override;
    void hide() noexcept override;
    std::shared_ptr<crisp::event::CtEventSource> eventSource() override;

    /// True when XOpenDisplay/XCreateSimpleWindow failed; callers must check
    /// this before using the window contract methods.
    bool isNull() const noexcept { return m_display == nullptr || m_window == 0; }

    /// True after a WM_DELETE_WINDOW ClientMessage was observed.
    bool closeRequested() const noexcept;

    /// Borrowed native handle for the RHI window-present backend. The pointer
    /// is owned by this window and stays valid until destruction. The RHI
    /// handle type is non-const void* but the backend only reads the POD.
    void* nativeHandle() const noexcept {
        return const_cast<void*>(static_cast<const void*>(&m_nativeHandle));
    }

    /// Resize the native window and wait for the X server to apply it.
    void resize(int width, int height) noexcept;

private:
    void* m_display = nullptr;
    std::uintptr_t m_window = 0;
    crisp::platform::CtX11WindowHandle m_nativeHandle{};
    std::shared_ptr<CtX11EventSource<CtUiEventSet>> m_eventSource;
};

} // namespace crisp::ui

#endif // CRISP_UI_X11
