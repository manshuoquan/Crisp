// test_wayland_platform.cpp - W-UI2 pure-logic window/protocol tests.
// No compositor is required: native side effects are suppressed after
// construction, while POD validation and xdg table locks stay deterministic.
// Hand-written test doubles, no mock framework.

#include <cstring>
#include <cstdint>

#include "test_harness.h"
#include "platform/ct_wayland_window_handle.h"
#include "ui/platform/wayland/ct_platform_window_wayland.h"
#include "ui/platform/wayland/ct_wayland_xdg_shell.h"

using crisp::platform::CtWaylandWindowHandle;
using crisp::platform::kWaylandWindowHandleMagic;
using crisp::ui::CtWaylandWindowCallLog;
using crisp::ui::CtWaylandWindowOp;
using crisp::ui::CtPlatformWindowWayland;
using crisp::ui::wayland::CtXdgInterfaceInfo;
using crisp::ui::wayland::CtXdgMessageInfo;

namespace {

bool hasSignature(const CtXdgMessageInfo& message, const char* expected) noexcept {
    return message.m_signature != nullptr &&
           std::strcmp(message.m_signature, expected) == 0;
}

bool hasName(const CtXdgInterfaceInfo& iface, const char* expected) noexcept {
    return iface.m_name != nullptr && std::strcmp(iface.m_name, expected) == 0;
}

bool hasName(const CtXdgMessageInfo& message, const char* expected) noexcept {
    return message.m_name != nullptr &&
           std::strcmp(message.m_name, expected) == 0;
}

} // namespace

TEST_CASE(wayland_window_handle_valid_and_invalid)
{
    int fakeSurface = 0;
    CtWaylandWindowHandle handle;
    handle.m_generation = 7u;
    handle.m_display = &fakeSurface;
    handle.m_surface = &fakeSurface;
    EXPECT_TRUE(crisp::platform::isValidWaylandWindowHandle(&handle));

    CtWaylandWindowHandle badMagic = handle;
    badMagic.m_magic = kWaylandWindowHandleMagic ^ 1u;
    EXPECT_FALSE(crisp::platform::isValidWaylandWindowHandle(&badMagic));

    CtWaylandWindowHandle noSurface = handle;
    noSurface.m_surface = nullptr;
    EXPECT_FALSE(crisp::platform::isValidWaylandWindowHandle(&noSurface));

    EXPECT_FALSE(crisp::platform::isValidWaylandWindowHandle(nullptr));

    // Pseudo handles are rejected by alignment/low-address checks before the
    // magic field is read; no invalid address is ever dereferenced.
    auto* pseudoOne = reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x1u));
    auto* pseudoSmall =
        reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x1234u));
    EXPECT_FALSE(crisp::platform::isValidWaylandWindowHandle(pseudoOne));
    EXPECT_FALSE(crisp::platform::isValidWaylandWindowHandle(pseudoSmall));
}

TEST_CASE(wayland_xdg_wm_base_table_locked)
{
    const CtXdgInterfaceInfo& info =
        crisp::ui::wayland::xdgWmBaseWireInterfaceInfo();
    EXPECT_TRUE(hasName(info, "xdg_wm_base"));
    EXPECT_EQ(info.m_version, 6);
    EXPECT_EQ(info.m_requestCount, static_cast<std::size_t>(4));
    EXPECT_EQ(info.m_eventCount, static_cast<std::size_t>(1));
    const CtXdgMessageInfo& wmBaseDestroy =
        info.m_requests[crisp::ui::wayland::kXdgWmBaseDestroyOpcode];
    EXPECT_EQ(wmBaseDestroy.m_isDestructor, true);
    EXPECT_TRUE(hasName(wmBaseDestroy, "destroy"));
    EXPECT_TRUE(hasSignature(wmBaseDestroy, ""));
    EXPECT_TRUE(hasSignature(info.m_requests[1], "n"));
    EXPECT_TRUE(hasSignature(info.m_requests[2], "no"));
    EXPECT_TRUE(hasSignature(info.m_requests[3], "u"));
    EXPECT_TRUE(hasSignature(info.m_events[0], "u"));
}

TEST_CASE(wayland_xdg_surface_table_locked)
{
    const CtXdgInterfaceInfo& info =
        crisp::ui::wayland::xdgSurfaceWireInterfaceInfo();
    EXPECT_TRUE(hasName(info, "xdg_surface"));
    EXPECT_EQ(info.m_version, 6);
    EXPECT_EQ(info.m_requestCount, static_cast<std::size_t>(4));
    EXPECT_EQ(info.m_eventCount, static_cast<std::size_t>(1));
    const CtXdgMessageInfo& surfaceDestroy =
        info.m_requests[crisp::ui::wayland::kXdgSurfaceDestroyOpcode];
    EXPECT_EQ(surfaceDestroy.m_isDestructor, true);
    EXPECT_TRUE(hasName(surfaceDestroy, "destroy"));
    EXPECT_TRUE(hasSignature(surfaceDestroy, ""));
    EXPECT_TRUE(hasSignature(info.m_requests[1], "n"));
    EXPECT_TRUE(hasSignature(info.m_requests[3], "u"));
    EXPECT_TRUE(hasSignature(info.m_events[0], "u"));

    // USED slots above lock their real signatures. get_xdg_popup is NEVER
    // called: only its slot count/opcode and the destroy slot are contractual;
    // no wrong short signature is treated as authoritative here.
    EXPECT_EQ(info.m_requests[crisp::ui::wayland::kXdgSurfaceGetPopupOpcode]
                  .m_isDestructor,
              false);
}

TEST_CASE(wayland_xdg_toplevel_table_locked)
{
    const CtXdgInterfaceInfo& info =
        crisp::ui::wayland::xdgToplevelWireInterfaceInfo();
    EXPECT_TRUE(hasName(info, "xdg_toplevel"));
    EXPECT_EQ(info.m_version, 6);
    EXPECT_EQ(info.m_requestCount, static_cast<std::size_t>(14));
    EXPECT_EQ(info.m_eventCount, static_cast<std::size_t>(4));
    const CtXdgMessageInfo& toplevelDestroy =
        info.m_requests[crisp::ui::wayland::kXdgToplevelDestroyOpcode];
    EXPECT_EQ(toplevelDestroy.m_isDestructor, true);
    EXPECT_TRUE(hasName(toplevelDestroy, "destroy"));
    EXPECT_TRUE(hasSignature(toplevelDestroy, ""));
    EXPECT_TRUE(hasSignature(info.m_requests[1], "s"));
    EXPECT_TRUE(hasSignature(info.m_events[0], "iiia"));
    EXPECT_TRUE(hasSignature(info.m_events[1], ""));
}

TEST_CASE(wayland_window_contract_and_configure_order)
{
    CtPlatformWindowWayland window("crisp-wayland", 640, 480);
    window.setNativeCallsDisabledForTest(true);

    const std::uint64_t generation = window.nativeHandle()->m_generation;
    EXPECT_TRUE(generation != 0u);
    EXPECT_EQ(window.nativeDisplay(), window.nativeHandle()->m_display);
#ifdef CRISP_UI_WAYLAND
    // Native builds own a W-UI3 input source only when the compositor offers
    // a wl_seat and acquisition succeeds. Headless compositors may omit the
    // seat, so a live surface with a null source is a valid degraded state;
    // its presence depends on the environment, so no assertion is made here.
    // The W-UI2 configure ordering is asserted directly below and is
    // independent of input. Logic-only builds are always null (#else).
#else
    EXPECT_TRUE(window.eventSource() == nullptr); // logic-only: no source
#endif

    if (window.isNull()) {
        // Degraded path: the adapter maps this to kSurfaceNotAttached for
        // surface calls and kUnsupportedOperation for non-surface calls.
        EXPECT_EQ(window.nativeDisplay(), nullptr);
        EXPECT_FALSE(window.ensureEglWindow());
    } else {
        EXPECT_TRUE(crisp::platform::isValidWaylandWindowHandle(
            window.nativeHandle()));
        EXPECT_FALSE(window.ensureEglWindow()); // suppressed by test hook
    }

    window.hide();
    EXPECT_EQ(window.nativeHandle()->m_generation, generation);
    EXPECT_EQ(window.nativeHandle()->m_eglWindow, nullptr);

    window.clearCallLogForTest();
    window.resize(320, 240);
    window.applyConfigure(11u, 320, 240);
    EXPECT_EQ(window.surfaceSize().width, 320);
    EXPECT_EQ(window.surfaceSize().height, 240);

    const CtWaylandWindowCallLog* log = window.callLogForTest();
    EXPECT_TRUE(log != nullptr);
    if (log == nullptr)
        return;
    EXPECT_EQ(log->m_count, static_cast<std::size_t>(3));
    EXPECT_EQ(log->m_ops[0], CtWaylandWindowOp::kAckConfigure);
    EXPECT_EQ(log->m_ops[1], CtWaylandWindowOp::kEglResize);
    EXPECT_EQ(log->m_ops[2], CtWaylandWindowOp::kCommit);
}
