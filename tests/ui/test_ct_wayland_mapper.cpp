// test_ct_wayland_mapper.cpp - W-UI1 portable Wayland mapper tests.
// Exercises the native-header-free mapper TU directly; the ring/registry
// native helpers are covered by the Wayland platform target in W-UI3.

#include <cstdint>
#include <variant>

#include "ui/platform/wayland/ct_wayland_mapper.h"
#include "test_harness.h"

namespace {

using crisp::input::CtKeyButton;
using crisp::input::CtKeyPayload;
using crisp::input::CtModifiers;
using crisp::input::CtMouseButton;
using crisp::input::CtMouseButtons;
using crisp::input::CtMousePayload;
using crisp::ui::CtSize;
using crisp::ui::platform::CtDblClickState;
using crisp::ui::platform::CtInputMapperResult;
using crisp::ui::platform::CtPlatformTimeAnchor;
using crisp::ui::platform::isInput;
using crisp::ui::wayland::CtWaylandMsg;
using crisp::ui::wayland::CtWaylandMsgType;
using crisp::ui::wayland::mapWaylandKey;
using crisp::ui::wayland::mapWaylandMouse;
using crisp::ui::wayland::normalizeWaylandKeySym;

TEST_CASE(wayland_keysym_normalization_keeps_semantic_range)
{
    EXPECT_EQ(normalizeWaylandKeySym('a'), static_cast<std::uint32_t>('A'));
    EXPECT_EQ(normalizeWaylandKeySym('z'), static_cast<std::uint32_t>('Z'));
    EXPECT_EQ(normalizeWaylandKeySym('7'), static_cast<std::uint32_t>('7'));
    EXPECT_EQ(normalizeWaylandKeySym(0xff09u), static_cast<std::uint32_t>(0xff09u));
    EXPECT_EQ(normalizeWaylandKeySym(0xffbeu), static_cast<std::uint32_t>(0xffbeu));
    EXPECT_EQ(normalizeWaylandKeySym(0xffffu), static_cast<std::uint32_t>(0xffffu));
    EXPECT_EQ(normalizeWaylandKeySym(0x01000041u), static_cast<std::uint32_t>(0u));
    EXPECT_EQ(normalizeWaylandKeySym(0x1fu), static_cast<std::uint32_t>(0u));
}

TEST_CASE(wayland_map_key_tab_repeat_and_release)
{
    CtWaylandMsg msg;
    msg.type = CtWaylandMsgType::kKeyPress;
    msg.keySym = 0xff09u;

    const CtInputMapperResult first =
        mapWaylandKey(msg, false, CtModifiers{});
    EXPECT_TRUE(isInput(first));
    const auto& pressed = std::get<CtKeyPayload>(first);
    EXPECT_EQ(pressed.key, CtKeyButton::kTab);
    EXPECT_TRUE(!pressed.isAutoRepeat);

    const CtInputMapperResult repeated =
        mapWaylandKey(msg, true, CtModifiers{});
    EXPECT_TRUE(std::get<CtKeyPayload>(repeated).isAutoRepeat);

    msg.type = CtWaylandMsgType::kKeyRelease;
    const CtInputMapperResult released =
        mapWaylandKey(msg, true, CtModifiers{});
    EXPECT_TRUE(!std::get<CtKeyPayload>(released).isAutoRepeat);
}

TEST_CASE(wayland_map_mouse_button_state_uses_held_mask)
{
    CtWaylandMsg msg;
    msg.type = CtWaylandMsgType::kButtonPress;
    msg.button = 0x110u; // BTN_LEFT
    msg.x = 5;
    msg.y = 6;
    msg.time = 100u;

    CtDblClickState dbl;
    const CtPlatformTimeAnchor anchor;
    const CtSize size{100, 100};
    const CtInputMapperResult press =
        mapWaylandMouse(msg, size, dbl, anchor, CtMouseButtons{});
    EXPECT_TRUE(isInput(press));
    const CtMousePayload& p = std::get<CtMousePayload>(press);
    EXPECT_TRUE(p.buttons.has(CtMouseButtons::kPrimary));
    EXPECT_TRUE(p.button.has_value());
    EXPECT_EQ(p.button.value(), CtMouseButton::kPrimary);

    msg.type = CtWaylandMsgType::kButtonRelease;
    const CtInputMapperResult release =
        mapWaylandMouse(msg, size, dbl, anchor, p.buttons);
    EXPECT_TRUE(!std::get<CtMousePayload>(release).buttons.has(
        CtMouseButtons::kPrimary));
}

} // namespace
