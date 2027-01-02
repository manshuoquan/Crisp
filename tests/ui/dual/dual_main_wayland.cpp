// dual_main_wayland.cpp - widget-tree dual-run, Wayland native mapper backend
// (W-UI4). Maps the FIXED semantic sequence from docs/ui/09 section 2 through
// mapWaylandMouse/mapWaylandKey (synthetic CtWaylandMsg - no compositor
// needed), then drives the shared widget tree. The log must match the
// 15-line golden in docs/ui/09 section 4 and, when a Qt host backend is
// configured, ui_qt.log byte-for-byte.

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

#include "ui/ct_input_mapper.h"
#include "ui/platform/wayland/ct_wayland_mapper.h"
#include "ui/platform/wayland/ct_wayland_types.h"
#include "ui_dual_common.h"
#include "ui_dual_model.h"

namespace {
using crisp::input::CtModifiers;
using crisp::input::CtMouseButtons;
using crisp::ui::dual::CtDualInput;
using crisp::ui::dual::CtUiDualModel;
using crisp::ui::platform::CtDblClickState;
using crisp::ui::platform::CtInputMapperResult;
using crisp::ui::platform::CtPlatformTimeAnchor;
using crisp::ui::platform::isInput;
using crisp::ui::wayland::CtWaylandMsg;
using crisp::ui::wayland::CtWaylandMsgType;
using crisp::ui::wayland::CtWaylandTimeAnchor;

/// BTN_LEFT: the evdev code mapWaylandMouse() translates to kPrimary.
constexpr std::uint32_t kLeftButton = 0x110u;
/// XKB_KEY_Tab: the semantic keysym preserved by normalizeWaylandKeySym().
constexpr std::uint32_t kTabKeySym = 0xff09u;

/// Append the mapped result (if it is an input payload) to `out`.
void appendIfInput(const CtInputMapperResult& r,
                   std::vector<CtDualInput>& out) {
    if (!isInput(r))
        return;
    if (std::holds_alternative<crisp::input::CtMousePayload>(r))
        out.emplace_back(std::get<crisp::input::CtMousePayload>(r));
    else
        out.emplace_back(std::get<crisp::input::CtKeyPayload>(r));
}

/// Translate an evdev button code to the held-button mask, mirroring the
/// event source's waylandButtonMask(). Only the left button is synthesized.
std::uint8_t buttonMask(std::uint32_t button) noexcept {
    return button == kLeftButton ? CtMouseButtons::kPrimary
                                 : CtMouseButtons::kNone;
}

/// Update the held-button mask exactly as the event source does (before
/// mapping), so release payloads carry the same button state as a real
/// compositor-driven press/release pair.
void updateHeldButtons(CtWaylandMsg& msg, CtMouseButtons& held) noexcept {
    const std::uint8_t mask = buttonMask(msg.button);
    if (msg.type == CtWaylandMsgType::kButtonPress)
        held.bits = static_cast<std::uint8_t>(held.bits | mask);
    else if (msg.type == CtWaylandMsgType::kButtonRelease)
        held.bits = static_cast<std::uint8_t>(held.bits & ~mask);
}

/// Map one synthetic press+release click (root-local x/y) into the input
/// list. Timestamps are spaced exactly like the X11/Qt backends so the
/// shared double-click detector behaves identically (no dbl-click events).
void appendClick(std::vector<CtDualInput>& out, const crisp::ui::CtSize& size,
                 CtDblClickState& dbl, const CtPlatformTimeAnchor& anchor,
                 CtMouseButtons& held, int x, int y,
                 std::uint32_t timeMs) {
    CtWaylandMsg down;
    down.type = CtWaylandMsgType::kButtonPress;
    down.button = kLeftButton;
    down.x = x;
    down.y = y;
    down.time = timeMs;
    updateHeldButtons(down, held);
    appendIfInput(
        crisp::ui::wayland::mapWaylandMouse(down, size, dbl, anchor, held),
        out);

    CtWaylandMsg up = down;
    up.type = CtWaylandMsgType::kButtonRelease;
    up.time = timeMs + 1;
    updateHeldButtons(up, held);
    appendIfInput(
        crisp::ui::wayland::mapWaylandMouse(up, size, dbl, anchor, held), out);
}

/// Build the docs/ui/09 section 2 fixed sequence as core payloads via the
/// Wayland mapper: baseline click, Tab x2, then the UI7 control clicks. No
/// axis and no double-click events (per D11/OQ10).
std::vector<CtDualInput> waylandSequence() {
    std::vector<CtDualInput> out;
    CtDblClickState dbl;
    CtMouseButtons held{};
    const crisp::ui::CtSize size{300, 220};
    const CtWaylandTimeAnchor anchor{};

    CtWaylandMsg down;
    down.type = CtWaylandMsgType::kButtonPress;
    down.button = kLeftButton;
    down.x = 50;
    down.y = 55;
    down.time = 1;
    updateHeldButtons(down, held);
    appendIfInput(
        crisp::ui::wayland::mapWaylandMouse(down, size, dbl, anchor, held),
        out);

    CtWaylandMsg up = down;
    up.type = CtWaylandMsgType::kButtonRelease;
    up.time = 2;
    updateHeldButtons(up, held);
    appendIfInput(
        crisp::ui::wayland::mapWaylandMouse(up, size, dbl, anchor, held), out);

    CtWaylandMsg tab;
    tab.type = CtWaylandMsgType::kKeyPress;
    tab.keySym = kTabKeySym;
    appendIfInput(
        crisp::ui::wayland::mapWaylandKey(tab, false, CtModifiers{}), out);
    appendIfInput(
        crisp::ui::wayland::mapWaylandKey(tab, false, CtModifiers{}), out);

    appendClick(out, size, dbl, anchor, held, 20, 122, 100);
    appendClick(out, size, dbl, anchor, held, 110, 122, 200);
    appendClick(out, size, dbl, anchor, held, 20, 155, 1000);
    appendClick(out, size, dbl, anchor, held, 20, 155, 3000);
    appendClick(out, size, dbl, anchor, held, 20, 90, 4000);
    appendClick(out, size, dbl, anchor, held, 110, 90, 5000);
    // UI8 W1-b fixed steps 9-12 (docs/ui/20 rev.3 sec. 5.2).
    appendClick(out, size, dbl, anchor, held, 50, 205, 6000);
    appendClick(out, size, dbl, anchor, held, 20, 205, 7000);
    out.emplace_back(crisp::ui::dual::CtDualStep{75});
    appendClick(out, size, dbl, anchor, held, 110, 180, 9000);
    return out;
}

} // namespace

int main(int argc, char** argv) {
    CtUiDualModel model;
    auto root = model.buildTree(); // keep the tree alive
    model.focusChain()->setFocus(model.edit());

    const std::vector<CtDualInput> inputs = waylandSequence();
    crisp::ui::dual::drivePayloads(model, inputs);

    const std::string path = crisp::ui::dual::parseLogPath(argc, argv);
    std::remove(path.c_str());
    std::ofstream out(path.c_str(), std::ios::trunc);
    if (!out) {
        std::fprintf(stderr, "wayland backend: cannot open log '%s'\n",
                     path.c_str());
        return 1;
    }
    for (const std::string& line : model.log())
        out << line << "\n";
    out.close();

    std::printf("wayland backend: log=%zu lines\n", model.log().size());
    return 0;
}
