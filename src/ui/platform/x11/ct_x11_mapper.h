#pragma once

// ct_x11_mapper.h - X11 message -> crisp::input mapper (B-UI1).
// Xlib constants stay in ct_x11_mapper.cpp; this header is portable.

#ifdef CRISP_UI_X11

#include "../../ct_input_mapper.h"
#include "ct_x11_types.h"

namespace crisp::ui::x11 {

/// Map a mouse message. `anchor` converts the X server time to steady_clock;
/// `dblClick` is explicit state owned by the event source (zero allocation).
crisp::ui::platform::CtInputMapperResult
mapX11Mouse(const CtX11Msg& msg, const crisp::ui::CtSize& widgetLocalSize,
            crisp::ui::platform::CtDblClickState& dblClick,
            const CtX11TimeAnchor& anchor) noexcept;

/// Map a key message. `isAutoRepeat` is decided by the event source from the
/// pressed-key set (X11 has no direct repeat bit like Win32 lParam bit 30).
crisp::ui::platform::CtInputMapperResult
mapX11Key(const CtX11Msg& msg, bool isAutoRepeat) noexcept;

/// Normalize a KeySym: lowercase ASCII letters become uppercase, other
/// printable ASCII values stay unchanged, non-printing keys use the shared
/// semantic table via CtKeySourceKind::kX11KeySym.
crisp::input::CtKeyButton normalizeX11KeySym(std::uint32_t keySym) noexcept;

} // namespace crisp::ui::x11

#endif // CRISP_UI_X11
