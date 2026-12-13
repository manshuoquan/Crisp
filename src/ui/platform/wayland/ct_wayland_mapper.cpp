// ct_wayland_mapper.cpp - portable Wayland input mapping (W-UI1).
// No libwayland/xkbcommon header; hot paths allocate nothing. Axis v5/v8
// sequence handling is W-UI3; this stage covers keys and basic mouse events.

#include "ct_wayland_mapper.h"

#include <optional>
#include <variant>

namespace crisp::ui::wayland {
namespace {

using crisp::input::CtKeyAction;
using crisp::input::CtKeyButton;
using crisp::input::CtKeyPayload;
using crisp::input::CtModifiers;
using crisp::input::CtMouseAction;
using crisp::input::CtMouseButton;
using crisp::input::CtMouseButtons;
using crisp::input::CtMousePayload;
using crisp::input::CtMouseScrollUnit;
using crisp::ui::platform::CtInputMapperResult;
using crisp::ui::platform::CtKeySourceKind;
using crisp::ui::platform::mapKeyToCt;

constexpr auto kWaylandDoubleClickGap = std::chrono::milliseconds(500);
constexpr int kWaylandDoubleClickDistance = 4;

CtKeyButton normalizedKeyToCt(std::uint32_t keySym) noexcept {
    if (keySym >= 'A' && keySym <= 'Z') {
        static constexpr CtKeyButton kUpper[] = {
            CtKeyButton::kA, CtKeyButton::kB, CtKeyButton::kC, CtKeyButton::kD,
            CtKeyButton::kE, CtKeyButton::kF, CtKeyButton::kG, CtKeyButton::kH,
            CtKeyButton::kI, CtKeyButton::kJ, CtKeyButton::kK, CtKeyButton::kL,
            CtKeyButton::kM, CtKeyButton::kN, CtKeyButton::kO, CtKeyButton::kP,
            CtKeyButton::kQ, CtKeyButton::kR, CtKeyButton::kS, CtKeyButton::kT,
            CtKeyButton::kU, CtKeyButton::kV, CtKeyButton::kW, CtKeyButton::kX,
            CtKeyButton::kY, CtKeyButton::kZ,
        };
        return kUpper[keySym - 'A'];
    }
    if (keySym >= '0' && keySym <= '9') {
        static constexpr CtKeyButton kDigit[] = {
            CtKeyButton::kD0, CtKeyButton::kD1, CtKeyButton::kD2,
            CtKeyButton::kD3, CtKeyButton::kD4, CtKeyButton::kD5,
            CtKeyButton::kD6, CtKeyButton::kD7, CtKeyButton::kD8,
            CtKeyButton::kD9,
        };
        return kDigit[keySym - '0'];
    }
    if (keySym == 0x20)
        return CtKeyButton::kSpace;
    return mapKeyToCt(CtKeySourceKind::kWaylandKeySym, keySym);
}

CtMouseButton changedButton(std::uint32_t code) noexcept {
    switch (code) {
    case 0x110: return CtMouseButton::kPrimary;   // BTN_LEFT
    case 0x111: return CtMouseButton::kSecondary; // BTN_RIGHT
    case 0x112: return CtMouseButton::kMiddle;    // BTN_MIDDLE
    case 0x113: return CtMouseButton::kX1;        // BTN_SIDE
    case 0x114: return CtMouseButton::kX2;        // BTN_EXTRA
    default:    return CtMouseButton::kNone;
    }
}

std::uint8_t buttonMask(CtMouseButton button) noexcept {
    switch (button) {
    case CtMouseButton::kPrimary:   return CtMouseButtons::kPrimary;
    case CtMouseButton::kSecondary: return CtMouseButtons::kSecondary;
    case CtMouseButton::kMiddle:    return CtMouseButtons::kMiddle;
    case CtMouseButton::kX1:        return CtMouseButtons::kX1;
    case CtMouseButton::kX2:        return CtMouseButtons::kX2;
    default:                        return CtMouseButtons::kNone;
    }
}

bool isBasicMouseMsg(CtWaylandMsgType type) noexcept {
    return type == CtWaylandMsgType::kButtonPress ||
           type == CtWaylandMsgType::kButtonRelease ||
           type == CtWaylandMsgType::kMotion;
}

bool isAxisMsg(CtWaylandMsgType type) noexcept {
    return type == CtWaylandMsgType::kAxis ||
           type == CtWaylandMsgType::kAxisValue120;
}

void fillScroll(CtMousePayload& payload, const CtWaylandMsg& msg) noexcept {
    payload.scrollUnit = (msg.type == CtWaylandMsgType::kAxisValue120)
                             ? CtMouseScrollUnit::kStep120
                             : CtMouseScrollUnit::kPixel;
    const int value = (msg.type == CtWaylandMsgType::kAxisValue120)
                          ? msg.axisValue120
                          : msg.axisValue;
    if (msg.axis == 0)
        payload.scrollDeltaX = value;
    else if (msg.axis == 1)
        payload.scrollDeltaY = value;
}

} // namespace

std::uint32_t normalizeWaylandKeySym(std::uint32_t keySym) noexcept {
    if (keySym >= 'a' && keySym <= 'z')
        keySym -= 0x20; // xkbcommon lowercase -> semantic uppercase
    if (keySym >= 0xff00u && keySym <= 0xffffu)
        return keySym; // semantic keysyms stay intact (Tab/F-keys/arrows/etc.)
    if (keySym >= 0x20 && keySym <= 0x7e)
        return keySym;
    return 0;
}

CtInputMapperResult mapWaylandKey(const CtWaylandMsg& msg, bool isAutoRepeat,
                                  CtModifiers rawModifiers) noexcept {
    if (msg.type != CtWaylandMsgType::kKeyPress &&
        msg.type != CtWaylandMsgType::kKeyRelease)
        return CtInputMapperResult{std::monostate{}};
    const std::uint32_t normalized = normalizeWaylandKeySym(msg.keySym);
    if (normalized == 0) {
        // Unknown symbols are dropped by the event source; no payload here.
        return CtInputMapperResult{std::monostate{}};
    }
    CtKeyPayload p;
    p.action = (msg.type == CtWaylandMsgType::kKeyPress)
                   ? CtKeyAction::kPress
                   : CtKeyAction::kRelease;
    p.key = normalizedKeyToCt(normalized);
    p.modifiers = rawModifiers;
    p.isAutoRepeat = isAutoRepeat && p.action == CtKeyAction::kPress;
    // text stays empty: keysym mapping is not a text event (D12).
    return CtInputMapperResult{p};
}

CtInputMapperResult mapWaylandMouse(
    const CtWaylandMsg& msg, const CtSize& widgetSize,
    crisp::ui::platform::CtDblClickState& dblClick,
    const crisp::ui::platform::CtPlatformTimeAnchor& anchor,
    CtMouseButtons heldButtons) noexcept {
    const bool axis = isAxisMsg(msg.type);
    if ((!isBasicMouseMsg(msg.type) && !axis) || widgetSize.isEmpty())
        return CtInputMapperResult{std::monostate{}};

    CtMousePayload p;
    p.action = (msg.type == CtWaylandMsgType::kButtonPress)
                   ? CtMouseAction::kPress
                   : ((msg.type == CtWaylandMsgType::kButtonRelease)
                          ? CtMouseAction::kRelease
                          : CtMouseAction::kMove);
    p.x = msg.x;
    p.y = msg.y;
    const CtMouseButton changed =
        (msg.type == CtWaylandMsgType::kMotion || axis)
            ? CtMouseButton::kNone
            : changedButton(msg.button);
    if (p.action == CtMouseAction::kPress)
        heldButtons.bits |= buttonMask(changed);
    else if (p.action == CtMouseAction::kRelease)
        heldButtons.bits &= static_cast<std::uint8_t>(~buttonMask(changed));
    p.buttons = heldButtons;
    p.button = (changed == CtMouseButton::kNone)
                   ? std::nullopt
                   : std::optional<CtMouseButton>{changed};
    p.timestamp = crisp::ui::platform::convertPlatformTime(anchor, msg.time);

    if (axis) {
        fillScroll(p, msg);
        return CtInputMapperResult{p};
    }
    if (p.action == CtMouseAction::kPress && p.button &&
        crisp::ui::platform::isDoubleClick(
            dblClick, p.timestamp, p.x, p.y, kWaylandDoubleClickGap,
            kWaylandDoubleClickDistance)) {
        p.action = CtMouseAction::kDblClick;
    }
    return CtInputMapperResult{p};
}

} // namespace crisp::ui::wayland
