#pragma once

// ct_wayland_mapper.h - portable Wayland message -> CRISP input mapper
// (W-UI1). FREE FUNCTIONS ONLY; no libwayland/xkbcommon header is exposed.

#include <cstdint>

#include "../../ct_input_mapper.h"
#include "../ct_time_anchor.h"
#include "ct_wayland_types.h"

namespace crisp::ui::wayland {

/// Normalize an xkbcommon keysym: 'a'-'z' -> 'A'-'Z', other ASCII 0x20-0x7E
/// unchanged, semantic keysyms in 0xff00-0xffff preserved; everything else
/// (including Unicode keysyms above 0xffff) is 0.
/// Portable TU; no libwayland/xkbcommon header; zero allocation.
std::uint32_t normalizeWaylandKeySym(std::uint32_t keySym) noexcept;

/// Map a Wayland mouse message into a CRISP input payload. `heldButtons`
/// is the strong-typed mask maintained by the event source.
crisp::ui::platform::CtInputMapperResult
mapWaylandMouse(const CtWaylandMsg& msg, const CtSize& widgetSize,
                crisp::ui::platform::CtDblClickState& dblClick,
                const crisp::ui::platform::CtPlatformTimeAnchor& anchor,
                crisp::input::CtMouseButtons heldButtons) noexcept;

/// Map a Wayland key message. `rawModifiers` comes from the effective xkb
/// modifier state; consumed modifiers are NOT part of the payload.
crisp::ui::platform::CtInputMapperResult
mapWaylandKey(const CtWaylandMsg& msg, bool isAutoRepeat,
              crisp::input::CtModifiers rawModifiers) noexcept;

} // namespace crisp::ui::wayland
