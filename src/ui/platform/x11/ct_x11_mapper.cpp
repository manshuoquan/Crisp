// ct_x11_mapper.cpp - X11 platform mapper TU (B-UI1).
// The ONLY sanctioned mapping from X11 messages into crisp::input payloads.
// Hot path: no heap allocation; all state is passed by value/reference.

#include "ct_x11_mapper.h"

#ifdef CRISP_UI_X11

#include <X11/Xlib.h>

#include <chrono>

using crisp::input::CtKeyAction;
using crisp::input::CtKeyButton;
using crisp::input::CtKeyPayload;
using crisp::input::CtModifiers;
using crisp::input::CtMouseAction;
using crisp::input::CtMouseButton;
using crisp::input::CtMouseButtons;
using crisp::input::CtMousePayload;
using crisp::ui::platform::CtDblClickState;
using crisp::ui::platform::CtInputMapperResult;
using crisp::ui::platform::isDoubleClick;
using crisp::ui::platform::mapKeyToCt;

namespace crisp::ui::x11 {
namespace {

constexpr std::chrono::milliseconds kDoubleClickGap{500};
constexpr int kDoubleClickDistance = 4;

CtModifiers modifiersFromState(unsigned int state) noexcept {
    CtModifiers m;
    if (state & ShiftMask)   m.bits |= CtModifiers::kShift;
    if (state & ControlMask) m.bits |= CtModifiers::kControl;
    if (state & Mod1Mask)    m.bits |= CtModifiers::kAlt;
    if (state & Mod4Mask)    m.bits |= CtModifiers::kMeta;
    return m;
}

CtMouseButtons buttonsFromState(unsigned int state) noexcept {
    CtMouseButtons b;
    if (state & Button1Mask) b.bits |= CtMouseButtons::kPrimary;
    if (state & Button2Mask) b.bits |= CtMouseButtons::kMiddle;
    if (state & Button3Mask) b.bits |= CtMouseButtons::kSecondary;
    return b;
}

CtMouseButtons::mask_type buttonMask(CtMouseButton button) noexcept {
    switch (button) {
    case CtMouseButton::kPrimary:   return CtMouseButtons::kPrimary;
    case CtMouseButton::kSecondary: return CtMouseButtons::kSecondary;
    case CtMouseButton::kMiddle:    return CtMouseButtons::kMiddle;
    case CtMouseButton::kX1:        return CtMouseButtons::kX1;
    case CtMouseButton::kX2:        return CtMouseButtons::kX2;
    default:                        return 0;
    }
}

CtMouseButton changedButton(unsigned int button) noexcept {
    switch (button) {
    case 1: return CtMouseButton::kPrimary;
    case 2: return CtMouseButton::kMiddle;
    case 3: return CtMouseButton::kSecondary;
    default: return CtMouseButton::kNone;
    }
}

bool isMouseMsg(CtX11MsgType type) noexcept {
    return type == CtX11MsgType::kButtonPress ||
           type == CtX11MsgType::kButtonRelease ||
           type == CtX11MsgType::kMotionNotify;
}

} // namespace

CtKeyButton normalizeX11KeySym(std::uint32_t keySym) noexcept {
    if (keySym >= 'a' && keySym <= 'z')
        keySym -= 0x20; // XK_a -> the same semantic key as VK_A / Qt::Key_A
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
    return mapKeyToCt(crisp::ui::platform::CtKeySourceKind::kX11KeySym,
                      keySym);
}

CtInputMapperResult mapX11Mouse(const CtX11Msg& msg,
                               const crisp::ui::CtSize& widgetLocalSize,
                               CtDblClickState& dblClick,
                               const CtX11TimeAnchor& anchor) noexcept {
    if (!isMouseMsg(msg.type) || widgetLocalSize.isEmpty())
        return CtInputMapperResult{std::monostate{}};

    CtMousePayload p;
    p.action = (msg.type == CtX11MsgType::kButtonPress)
                   ? CtMouseAction::kPress
                   : ((msg.type == CtX11MsgType::kButtonRelease)
                          ? CtMouseAction::kRelease
                          : CtMouseAction::kMove);
    p.x = msg.x;
    p.y = msg.y;
    const CtMouseButton changed = (msg.type == CtX11MsgType::kMotionNotify)
                                      ? CtMouseButton::kNone
                                      : changedButton(msg.button);
    CtMouseButtons held = buttonsFromState(msg.state);
    if (p.action == CtMouseAction::kPress)
        held.bits |= buttonMask(changed);
    else if (p.action == CtMouseAction::kRelease)
        held.bits &= ~buttonMask(changed);
    p.buttons = held;
    p.button = (changed == CtMouseButton::kNone)
                   ? std::nullopt
                   : std::optional<CtMouseButton>{changed};
    p.modifiers = modifiersFromState(msg.state);
    p.timestamp = convertX11Time(anchor, msg.time);

    if (p.action == CtMouseAction::kPress && p.button &&
        isDoubleClick(dblClick, p.timestamp, p.x, p.y, kDoubleClickGap,
                      kDoubleClickDistance)) {
        p.action = CtMouseAction::kDblClick;
    }
    (void)widgetLocalSize; // UI3 payload coordinates are already widget-local
    return CtInputMapperResult{p};
}

CtInputMapperResult mapX11Key(const CtX11Msg& msg,
                              bool isAutoRepeat) noexcept {
    if (msg.type != CtX11MsgType::kKeyPress &&
        msg.type != CtX11MsgType::kKeyRelease)
        return CtInputMapperResult{std::monostate{}};
    CtKeyPayload p;
    p.action = (msg.type == CtX11MsgType::kKeyPress)
                   ? CtKeyAction::kPress
                   : CtKeyAction::kRelease;
    p.key = normalizeX11KeySym(msg.keySym);
    p.modifiers = modifiersFromState(msg.state);
    p.isAutoRepeat = isAutoRepeat && p.action == CtKeyAction::kPress;
    // text stays empty (D12): X11 KeyPress is not a text event.
    return CtInputMapperResult{p};
}

} // namespace crisp::ui::x11

#endif // CRISP_UI_X11
