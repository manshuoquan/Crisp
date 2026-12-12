// ct_input_mapper.cpp - UI3 CORE mapper TU: the PORTABLE SHARED MAPPING
// TABLE only (MUST-7). ZERO Qt/Win32 compile dependency - mapWin32* lives
// in platform/ct_input_mapper_win32.cpp, mapBridge* in
// platform/ct_input_mapper_bridge.cpp.
// Authoritative spec: docs/ui/06-ui3-architecture.md section 4.3.
//
// The shared SEMANTIC table maps normalized platform key values to
// CtKeyButton. Non-printing key value spaces differ across platforms
// (Win32 VK 8-bit vs Qt::Key enum vs X11/Wayland keysym) - each platform
// TU normalizes its values to the semantic key name. Zero allocation on
// every hot path (design principle 5).

#include <cstdlib>

#include "ct_input_mapper.h"

namespace crisp::ui::platform {
namespace {

using crisp::input::CtKeyButton;

CtKeyButton mapWin32Key(std::uint32_t key) noexcept {
    switch (key) {
    case 0x70: return CtKeyButton::kF1;       // VK_F1
    case 0x71: return CtKeyButton::kF2;
    case 0x72: return CtKeyButton::kF3;
    case 0x73: return CtKeyButton::kF4;
    case 0x74: return CtKeyButton::kF5;
    case 0x75: return CtKeyButton::kF6;
    case 0x76: return CtKeyButton::kF7;
    case 0x77: return CtKeyButton::kF8;
    case 0x78: return CtKeyButton::kF9;
    case 0x79: return CtKeyButton::kF10;
    case 0x7A: return CtKeyButton::kF11;
    case 0x7B: return CtKeyButton::kF12;
    case 0x26: return CtKeyButton::kArrowUp;
    case 0x28: return CtKeyButton::kArrowDown;
    case 0x25: return CtKeyButton::kArrowLeft;
    case 0x27: return CtKeyButton::kArrowRight;
    case 0x24: return CtKeyButton::kHome;
    case 0x23: return CtKeyButton::kEnd;
    case 0x21: return CtKeyButton::kPageUp;
    case 0x22: return CtKeyButton::kPageDown;
    case 0x0D: return CtKeyButton::kEnter;
    case 0x08: return CtKeyButton::kBackspace;
    case 0x2E: return CtKeyButton::kDelete;
    case 0x2D: return CtKeyButton::kInsert;
    case 0x09: return CtKeyButton::kTab;
    case 0x1B: return CtKeyButton::kEscape;
    case 0x20: return CtKeyButton::kSpace;
    case 0x14: return CtKeyButton::kCapsLock;
    default:   return CtKeyButton::kUnknown;
    }
}

CtKeyButton mapQtKey(std::uint32_t key) noexcept {
    switch (key) {
    case 0x01000030: return CtKeyButton::kF1;
    case 0x01000031: return CtKeyButton::kF2;
    case 0x01000032: return CtKeyButton::kF3;
    case 0x01000033: return CtKeyButton::kF4;
    case 0x01000034: return CtKeyButton::kF5;
    case 0x01000035: return CtKeyButton::kF6;
    case 0x01000036: return CtKeyButton::kF7;
    case 0x01000037: return CtKeyButton::kF8;
    case 0x01000038: return CtKeyButton::kF9;
    case 0x01000039: return CtKeyButton::kF10;
    case 0x0100003a: return CtKeyButton::kF11;
    case 0x0100003b: return CtKeyButton::kF12;
    case 0x01000013: return CtKeyButton::kArrowUp;
    case 0x01000015: return CtKeyButton::kArrowDown;
    case 0x01000012: return CtKeyButton::kArrowLeft;
    case 0x01000014: return CtKeyButton::kArrowRight;
    case 0x01000010: return CtKeyButton::kHome;
    case 0x01000011: return CtKeyButton::kEnd;
    case 0x01000016: return CtKeyButton::kPageUp;
    case 0x01000017: return CtKeyButton::kPageDown;
    case 0x01000004: return CtKeyButton::kEnter;
    case 0x01000003: return CtKeyButton::kBackspace;
    case 0x01000007: return CtKeyButton::kDelete;
    case 0x01000006: return CtKeyButton::kInsert;
    case 0x01000001: return CtKeyButton::kTab;
    case 0x01000000: return CtKeyButton::kEscape;
    case 0x20:       return CtKeyButton::kSpace;
    case 0x01000024: return CtKeyButton::kCapsLock;
    default:         return CtKeyButton::kUnknown;
    }
}

CtKeyButton mapX11KeySym(std::uint32_t key) noexcept {
    switch (key) {
    case 0xffbe: return CtKeyButton::kF1;       // XK_F1
    case 0xffbf: return CtKeyButton::kF2;
    case 0xffc0: return CtKeyButton::kF3;
    case 0xffc1: return CtKeyButton::kF4;
    case 0xffc2: return CtKeyButton::kF5;
    case 0xffc3: return CtKeyButton::kF6;
    case 0xffc4: return CtKeyButton::kF7;
    case 0xffc5: return CtKeyButton::kF8;
    case 0xffc6: return CtKeyButton::kF9;
    case 0xffc7: return CtKeyButton::kF10;
    case 0xffc8: return CtKeyButton::kF11;
    case 0xffc9: return CtKeyButton::kF12;
    case 0xff52: return CtKeyButton::kArrowUp;
    case 0xff54: return CtKeyButton::kArrowDown;
    case 0xff51: return CtKeyButton::kArrowLeft;
    case 0xff53: return CtKeyButton::kArrowRight;
    case 0xff50: return CtKeyButton::kHome;
    case 0xff57: return CtKeyButton::kEnd;
    case 0xff55: return CtKeyButton::kPageUp;
    case 0xff56: return CtKeyButton::kPageDown;
    case 0xff0d: return CtKeyButton::kEnter;
    case 0xff08: return CtKeyButton::kBackspace;
    case 0xffff: return CtKeyButton::kDelete;
    case 0xff63: return CtKeyButton::kInsert;
    case 0xff09: return CtKeyButton::kTab;
    case 0xff1b: return CtKeyButton::kEscape;
    case 0x20:   return CtKeyButton::kSpace;
    case 0xffe5: return CtKeyButton::kCapsLock;
    default:     return CtKeyButton::kUnknown;
    }
}

// Wayland/xkbcommon semantic keysyms share the X11 values by design. Keep
// this table value-identical to mapX11KeySym(); W-UI4 Tab x2 dual-run golden
// depends on it.
CtKeyButton mapWaylandKeySym(std::uint32_t key) noexcept {
    switch (key) {
    case 0xffbe: return CtKeyButton::kF1;       // XKB_KEY_F1
    case 0xffbf: return CtKeyButton::kF2;
    case 0xffc0: return CtKeyButton::kF3;
    case 0xffc1: return CtKeyButton::kF4;
    case 0xffc2: return CtKeyButton::kF5;
    case 0xffc3: return CtKeyButton::kF6;
    case 0xffc4: return CtKeyButton::kF7;
    case 0xffc5: return CtKeyButton::kF8;
    case 0xffc6: return CtKeyButton::kF9;
    case 0xffc7: return CtKeyButton::kF10;
    case 0xffc8: return CtKeyButton::kF11;
    case 0xffc9: return CtKeyButton::kF12;
    case 0xff52: return CtKeyButton::kArrowUp;
    case 0xff54: return CtKeyButton::kArrowDown;
    case 0xff51: return CtKeyButton::kArrowLeft;
    case 0xff53: return CtKeyButton::kArrowRight;
    case 0xff50: return CtKeyButton::kHome;
    case 0xff57: return CtKeyButton::kEnd;
    case 0xff55: return CtKeyButton::kPageUp;
    case 0xff56: return CtKeyButton::kPageDown;
    case 0xff0d: return CtKeyButton::kEnter;
    case 0xff08: return CtKeyButton::kBackspace;
    case 0xffff: return CtKeyButton::kDelete;
    case 0xff63: return CtKeyButton::kInsert;
    case 0xff09: return CtKeyButton::kTab;
    case 0xff1b: return CtKeyButton::kEscape;
    case 0x20:   return CtKeyButton::kSpace;
    case 0xffe5: return CtKeyButton::kCapsLock;
    default:     return CtKeyButton::kUnknown;
    }
}

} // namespace

crisp::input::CtKeyButton mapKeyToCt(CtKeySourceKind kind,
                                      std::uint32_t platformKey) noexcept {
    switch (kind) {
    case CtKeySourceKind::kWin32Vk:    return mapWin32Key(platformKey);
    case CtKeySourceKind::kQtKey:      return mapQtKey(platformKey);
    case CtKeySourceKind::kX11KeySym:  return mapX11KeySym(platformKey);
    case CtKeySourceKind::kWaylandKeySym:
        return mapWaylandKeySym(platformKey);
    }
    return crisp::input::CtKeyButton::kUnknown;
}

bool isDoubleClick(CtDblClickState& state,
                   std::chrono::steady_clock::time_point now,
                   int x, int y,
                   std::chrono::milliseconds maxGap,
                   int maxDistance) noexcept {
    const bool hit = state.m_hasLast &&
                     (now - state.m_lastPress) <= maxGap &&
                     std::abs(x - state.m_lastX) <= maxDistance &&
                     std::abs(y - state.m_lastY) <= maxDistance;
    // Record this press as the new first press either way (a double click
    // can only be decided against the PREVIOUS press).
    state.m_lastPress = now;
    state.m_lastX = x;
    state.m_lastY = y;
    state.m_hasLast = true;
    return hit;
}

} // namespace crisp::ui::platform
