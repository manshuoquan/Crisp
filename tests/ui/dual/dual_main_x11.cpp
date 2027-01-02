// dual_main_x11.cpp - widget-tree dual-run, X11 native mapper backend
// (B-UI2). Maps the FIXED semantic sequence through mapX11Mouse/mapX11Key
// (synthetic CtX11Msg -- no X server needed), then drives the shared widget
// tree. The log must match dual_run_ui_qt byte-for-byte.

#include <cstdio>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "ui/ct_input_mapper.h"
#include "ui/platform/x11/ct_x11_mapper.h"
#include "ui/platform/x11/ct_x11_types.h"
#include "ui_dual_common.h"
#include "ui_dual_model.h"

namespace {
using crisp::ui::dual::CtDualInput;
using crisp::ui::dual::CtUiDualModel;
using crisp::ui::platform::CtDblClickState;
using crisp::ui::platform::CtInputMapperResult;
using crisp::ui::platform::isInput;
using crisp::ui::x11::CtX11Msg;
using crisp::ui::x11::CtX11MsgType;
using crisp::ui::x11::CtX11TimeAnchor;

void appendIfInput(const CtInputMapperResult& r,
                   std::vector<CtDualInput>& out) {
    if (!isInput(r))
        return;
    if (std::holds_alternative<crisp::input::CtMousePayload>(r))
        out.emplace_back(std::get<crisp::input::CtMousePayload>(r));
    else
        out.emplace_back(std::get<crisp::input::CtKeyPayload>(r));
}

std::vector<CtDualInput> x11Sequence() {
    std::vector<CtDualInput> out;
    CtDblClickState dbl;
    const crisp::ui::CtSize size{300, 220};
    const CtX11TimeAnchor anchor{};

    const auto appendClick = [&](int x, int y, std::uint32_t timeMs) {
        CtX11Msg down;
        down.type = CtX11MsgType::kButtonPress;
        down.button = 1;
        down.x = x;
        down.y = y;
        down.time = timeMs;
        appendIfInput(
            crisp::ui::x11::mapX11Mouse(down, size, dbl, anchor), out);

        CtX11Msg up = down;
        up.type = CtX11MsgType::kButtonRelease;
        up.time = timeMs + 1;
        appendIfInput(
            crisp::ui::x11::mapX11Mouse(up, size, dbl, anchor), out);
    };

    CtX11Msg down;
    down.type = CtX11MsgType::kButtonPress;
    down.button = 1;
    down.x = 50;
    down.y = 55;
    down.time = 1;
    appendIfInput(
        crisp::ui::x11::mapX11Mouse(down, size, dbl, anchor), out);

    CtX11Msg up = down;
    up.type = CtX11MsgType::kButtonRelease;
    up.time = 2;
    appendIfInput(
        crisp::ui::x11::mapX11Mouse(up, size, dbl, anchor), out);

    CtX11Msg tab;
    tab.type = CtX11MsgType::kKeyPress;
    tab.keySym = 0xff09; // XK_Tab
    appendIfInput(crisp::ui::x11::mapX11Key(tab, false), out);
    appendIfInput(crisp::ui::x11::mapX11Key(tab, false), out);

    appendClick(20, 122, 100);  // tool button (10,12)
    appendClick(110, 122, 200); // checkable push button (10,12)
    appendClick(20, 155, 1000); // tri-state: Unchecked -> Partial
    appendClick(20, 155, 3000); // tri-state: Partial -> Checked
    appendClick(20, 90, 4000);  // radio1
    appendClick(110, 90, 5000); // radio2 (clears radio1)
    // UI8 W1-b fixed steps 9-12 (docs/ui/20 rev.3 sec. 5.2).
    appendClick(50, 205, 6000);  // slider track -> V 12 50
    appendClick(20, 205, 7000);  // slider track -> V 12 3
    out.emplace_back(crisp::ui::dual::CtDualStep{75});
    appendClick(110, 180, 9000); // group box indicator -> T 11 2
    return out;
}

} // namespace

int main(int argc, char** argv) {
    CtUiDualModel model;
    auto root = model.buildTree();
    model.focusChain()->setFocus(model.edit());

    const std::vector<CtDualInput> inputs = x11Sequence();
    crisp::ui::dual::drivePayloads(model, inputs);

    const std::string path = crisp::ui::dual::parseLogPath(argc, argv);
    std::remove(path.c_str());
    std::ofstream out(path.c_str(), std::ios::trunc);
    if (!out) {
        std::fprintf(stderr, "x11 backend: cannot open log '%s'\n",
                     path.c_str());
        return 1;
    }
    for (const std::string& line : model.log())
        out << line << "\n";
    out.close();

    std::printf("x11 backend: log=%zu lines\n", model.log().size());
    return 0;
}
