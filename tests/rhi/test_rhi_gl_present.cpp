// test_rhi_gl_present.cpp - RHI5 OpenGL window-present tests (doc 13).
//
// Probe-guarded by gl_present_main.cpp; without GL >=3.3 / an interactive
// desktop the window cases set headlessSkipped() so the binary returns 77.
// Hand-written test doubles only (no mock framework).

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include "rhi/gl/ct_render_device_gl.h"
#include "rhi_present_skip.h"
#include "test_harness.h"

#ifdef CRISP_RHI_OPENGL

#include <windows.h>

using crisp::rhi::CtRhiDeviceDesc;
using crisp::rhi::CtRhiDrawCmd;
using crisp::rhi::CtRhiError;
using crisp::rhi::CtRhiPixelFormat;
using crisp::rhi::CtRhiReadback;
using crisp::rhi::CtRhiRect;
using crisp::rhi::CtRhiSize;
using crisp::rhi::CtRhiSurfaceHandle;
using crisp::rhi::CtRhiSurfaceId;
using crisp::rhi::CtRhiTextureDesc;
using crisp::rhi::CtRhiVertex;
using crisp::rhi::CtRenderDeviceGl;

namespace {

/// The single cross-TU skip flag (doc 13 section 7 / B-NEW-1).
bool s_headless = false;

constexpr wchar_t kPresentWindowClass[] = L"CRISP_RHI_GL_PRESENT_TEST";

/// Register the process-wide window class; never unregistered (a window may
/// still be alive when a later case runs).
bool ensureWindowClass() noexcept {
    static const bool s_ok = [] {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kPresentWindowClass;
        return RegisterClassExW(&wc) != 0 ||
               GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    }();
    return s_ok;
}

/// Create a visible (not activated) test window so WGL SwapBuffers has a real
/// surface on interactive desktops. Returns nullptr on headless systems.
HWND createPresentWindow(int clientW, int clientH) noexcept {
    if (!ensureWindowClass())
        return nullptr;
    RECT rc{0, 0, clientW, clientH};
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowExW(
        0, kPresentWindowClass, L"rhi_gl_present_test", WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left,
        rc.bottom - rc.top, nullptr, nullptr, GetModuleHandleW(nullptr),
        nullptr);
    if (hwnd)
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    return hwnd;
}

/// Attach a window to the device. Once CreateWindowExW has succeeded, an
/// attach failure is a REAL failure (doc 13 section 7 / audit WARN): it must
/// be asserted, never converted to an environment skip.
CtRhiError attachWindow(CtRenderDeviceGl& dev, HWND hwnd) noexcept {
    CtRhiSurfaceHandle h;
    h.native = reinterpret_cast<void*>(hwnd);
    return dev.attachSurface(h);
}

CtRhiError registerWindow(CtRenderDeviceGl& dev, HWND hwnd,
                          crisp::rhi::CtRhiSurfaceId& id) noexcept {
    CtRhiSurfaceHandle h;
    h.native = reinterpret_cast<void*>(hwnd);
    return dev.registerSurface(h, id);
}

CtRhiDeviceDesc presentDesc(int w, int h) noexcept {
    CtRhiDeviceDesc d;
    d.api = crisp::rhi::CtRhiApi::kOpenGL;
    d.surfaceSize = CtRhiSize{w, h};
    return d;
}

/// The CLIENT area is authoritative for present (doc 13 section 5.4): DPI
/// scaling may make it differ from the requested window size. The device
/// targets MUST be sized to the actual client rect, or blit returns
/// kTargetSizeInvalid.
void clientSize(HWND hwnd, int& w, int& h) noexcept {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    w = rc.right - rc.left;
    h = rc.bottom - rc.top;
}

void makeQuad(CtRhiVertex out[6], int x, int y, int w, int h,
              std::uint32_t rgba) noexcept {
    const float fx = static_cast<float>(x), fy = static_cast<float>(y);
    const float fx1 = static_cast<float>(x + w), fy1 = static_cast<float>(y + h);
    out[0] = {fx, fy, 0, 0, rgba};
    out[1] = {fx1, fy, 0, 0, rgba};
    out[2] = {fx1, fy1, 0, 0, rgba};
    out[3] = out[0];
    out[4] = out[2];
    out[5] = {fx, fy1, 0, 0, rgba};
}

std::uint32_t packRgba(std::uint8_t r, std::uint8_t g, std::uint8_t b,
                       std::uint8_t a) noexcept {
    return static_cast<std::uint32_t>(r) |
           (static_cast<std::uint32_t>(g) << 8) |
           (static_cast<std::uint32_t>(b) << 16) |
           (static_cast<std::uint32_t>(a) << 24);
}

/// Create device + target + solid pipeline for a present test frame.
struct FrameKit {
    std::unique_ptr<CtRenderDeviceGl> dev;
    std::unique_ptr<crisp::rhi::CtRhiTexture> target;
    std::unique_ptr<crisp::rhi::CtRhiPipeline> pipe;
};

FrameKit makeFrame(int w, int h,
                   CtRhiPixelFormat format =
                       CtRhiPixelFormat::kRgba8Unorm) noexcept {
    FrameKit kit;
    CtRhiError err = CtRhiError::kOk;
    kit.dev = CtRenderDeviceGl::create(presentDesc(w, h), err);
    if (!kit.dev) return kit;
    CtRhiTextureDesc td;
    td.width = w; td.height = h; td.format = format; td.renderTarget = true;
    kit.target = kit.dev->createTexture(td, err);
    crisp::rhi::CtRhiPipelineDesc pd;
    pd.colorFormat = format;
    kit.pipe = kit.dev->createPipeline(pd, err);
    return kit;
}

/// Draw one solid quad into the kit's target and end the frame.
void drawFrame(FrameKit& kit, int x, int y, int w, int h,
               std::uint32_t rgba) noexcept {
    CtRhiVertex q[6];
    makeQuad(q, x, y, w, h, rgba);
    kit.dev->beginFrame(kit.target.get());
    kit.dev->uploadVertices(q, 6);
    CtRhiDrawCmd c;
    c.pipeline = kit.pipe.get();
    c.vertexCount = 6;
    c.scissor = CtRhiRect{0, 0, 64, 64};
    kit.dev->draw(&c, 1);
    kit.dev->endFrame();
}

} // namespace

namespace crisp::test {
bool headlessSkipped() noexcept { return s_headless; }
} // namespace crisp::test

// --- P1: off-screen blit/present are successful no-ops ----------------------
TEST_CASE(rhi_present_offscreen_noop)
{
    CtRhiError err = CtRhiError::kOk;
    auto dev = CtRenderDeviceGl::create(presentDesc(16, 16), err);
    if (!dev) return;
    EXPECT_EQ(static_cast<int>(dev->blitColorTargetToBackbuffer(CtRhiRect{})),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev->present()), static_cast<int>(CtRhiError::kOk));
}

// --- P2: null and invalid handles are refused -------------------------------
TEST_CASE(rhi_present_invalid_handles)
{
    CtRhiError err = CtRhiError::kOk;
    auto dev = CtRenderDeviceGl::create(presentDesc(16, 16), err);
    if (!dev) return;
    CtRhiSurfaceHandle nullHandle;
    EXPECT_EQ(static_cast<int>(dev->attachSurface(nullHandle)),
              static_cast<int>(CtRhiError::kSurfaceNotAttached));
    CtRhiSurfaceHandle fake;
    fake.native = reinterpret_cast<void*>(0x1234);
    EXPECT_EQ(static_cast<int>(dev->attachSurface(fake)),
              static_cast<int>(CtRhiError::kSurfaceNotAttached));
}

// --- P3: real window lifecycle + resize + detach ----------------------------
TEST_CASE(rhi_present_window_lifecycle)
{
    HWND hwnd = createPresentWindow(64, 48);
    if (!hwnd) { s_headless = true; return; } // environment skip (not a failure)
    int cw = 0, ch = 0;
    clientSize(hwnd, cw, ch); // client area is authoritative (DPI scaling)

    FrameKit kit = makeFrame(cw, ch);
    if (!kit.dev) { DestroyWindow(hwnd); return; } // GL probe already handled
    // Window creation succeeded: attach failure is a real defect, not skip.
    EXPECT_EQ(static_cast<int>(attachWindow(*kit.dev, hwnd)),
              static_cast<int>(CtRhiError::kOk));
    drawFrame(kit, 4, 4, 16, 16, packRgba(200, 100, 50, 255));
    EXPECT_EQ(static_cast<int>(kit.dev->blitColorTargetToBackbuffer(CtRhiRect{})),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(kit.dev->present()), static_cast<int>(CtRhiError::kOk));

    // Resize the window; target must be rebuilt before blit.
    SetWindowPos(hwnd, nullptr, 0, 0, cw + 16, ch + 8,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    EXPECT_EQ(static_cast<int>(kit.dev->resizeTarget(cw + 16, ch + 8)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(kit.dev->blitColorTargetToBackbuffer(CtRhiRect{})),
              static_cast<int>(CtRhiError::kResourceLimit)); // stale target
    // Detach returns to off-screen semantics; device must be reset before
    // destroying the window (it borrows the HWND/DC).
    kit.dev->detachSurface();
    EXPECT_EQ(static_cast<int>(kit.dev->present()), static_cast<int>(CtRhiError::kOk));
    kit.dev.reset();
    DestroyWindow(hwnd);
}

// --- P4: mirror direction via default-framebuffer glReadPixels --------------
TEST_CASE(rhi_present_mirror_direction)
{
    HWND hwnd = createPresentWindow(32, 32);
    if (!hwnd) { s_headless = true; return; }
    int W = 0, H = 0;
    clientSize(hwnd, W, H);

    FrameKit kit = makeFrame(W, H);
    if (!kit.dev) { DestroyWindow(hwnd); return; }
    EXPECT_EQ(static_cast<int>(attachWindow(*kit.dev, hwnd)),
              static_cast<int>(CtRhiError::kOk));
    // UI top row red, bottom row blue.
    drawFrame(kit, 0, 0, W, 1, packRgba(255, 0, 0, 255));
    drawFrame(kit, 0, H - 1, W, 1, packRgba(0, 0, 255, 255));
    // Blit to the default framebuffer (current DC = window). Then read the
    // DEFAULT framebuffer directly (before SwapBuffers) to test the 1-v flip.
    EXPECT_EQ(static_cast<int>(kit.dev->blitColorTargetToBackbuffer(CtRhiRect{})),
              static_cast<int>(CtRhiError::kOk));
    std::uint8_t top[4] = {}, bottom[4] = {};
    // The readback hook requires an attached window, so a false here means a
    // logic bug, not an environment condition (audit WARN): assert it.
    EXPECT_TRUE(kit.dev->readDefaultFramebufferForTest(top, bottom, W, H));
    // Screen top (last GL row) must be red; screen bottom (GL row 0) blue.
    EXPECT_GE(top[0], 200u);
    EXPECT_GE(bottom[2], 200u);
    EXPECT_EQ(static_cast<int>(kit.dev->present()), static_cast<int>(CtRhiError::kOk));
    kit.dev.reset();
    DestroyWindow(hwnd);
}

// --- RHI7/T5: an sRGB target keeps the exact same 1-v present mirror --------
TEST_CASE(rhi7_present_mirror_direction_srgb)
{
    HWND hwnd = createPresentWindow(32, 32);
    if (!hwnd) { s_headless = true; return; }
    int W = 0, H = 0;
    clientSize(hwnd, W, H);

    FrameKit kit = makeFrame(W, H, CtRhiPixelFormat::kRgba8UnormSrgb);
    if (!kit.dev) { DestroyWindow(hwnd); return; }
    EXPECT_EQ(static_cast<int>(attachWindow(*kit.dev, hwnd)),
              static_cast<int>(CtRhiError::kOk));
    drawFrame(kit, 0, 0, W, 1, packRgba(255, 0, 0, 255));
    drawFrame(kit, 0, H - 1, W, 1, packRgba(0, 0, 255, 255));
    EXPECT_EQ(static_cast<int>(kit.dev->blitColorTargetToBackbuffer(CtRhiRect{})),
              static_cast<int>(CtRhiError::kOk));
    std::uint8_t top[4] = {}, bottom[4] = {};
    EXPECT_TRUE(kit.dev->readDefaultFramebufferForTest(top, bottom, W, H));
    // Encoding preserves 0/255 endpoints, so the mirror check is unchanged.
    EXPECT_GE(top[0], 200u);
    EXPECT_LE(top[2], 55u);
    EXPECT_GE(bottom[2], 200u);
    EXPECT_LE(bottom[0], 55u);
    EXPECT_EQ(static_cast<int>(kit.dev->present()), static_cast<int>(CtRhiError::kOk));
    kit.dev.reset();
    DestroyWindow(hwnd);
}

// --- P5: target size mismatch is refused ------------------------------------
TEST_CASE(rhi_present_size_mismatch)
{
    constexpr int W = 32, H = 32;
    HWND hwnd = createPresentWindow(W, H);
    if (!hwnd) { s_headless = true; return; }

    FrameKit kit = makeFrame(W, H);
    if (!kit.dev) { DestroyWindow(hwnd); return; }
    EXPECT_EQ(static_cast<int>(attachWindow(*kit.dev, hwnd)),
              static_cast<int>(CtRhiError::kOk));
    // Create a target of the WRONG size (16x16 vs window 32x32).
    CtRhiError err = CtRhiError::kOk;
    CtRhiTextureDesc td;
    td.width = 16; td.height = 16; td.renderTarget = true;
    auto small = kit.dev->createTexture(td, err);
    if (!small) { kit.dev.reset(); DestroyWindow(hwnd); return; }
    kit.dev->beginFrame(small.get());
    kit.dev->endFrame();
    EXPECT_EQ(static_cast<int>(kit.dev->blitColorTargetToBackbuffer(CtRhiRect{})),
              static_cast<int>(CtRhiError::kTargetSizeInvalid));
    kit.dev.reset();
    DestroyWindow(hwnd);
}

// --- P6: failed attach leaves the device fully usable off-screen ------------
TEST_CASE(rhi_present_failed_attach_leaves_no_residue)
{
    // Use a valid window class but an already-destroyed HWND to force a
    // deterministic failure, then verify off-screen rendering still works.
    HWND hwnd = createPresentWindow(16, 16);
    if (!hwnd) { s_headless = true; return; }
    FrameKit kit = makeFrame(16, 16);
    if (!kit.dev) { DestroyWindow(hwnd); return; }
    HWND destroyed = hwnd;
    DestroyWindow(destroyed);
    CtRhiSurfaceHandle h;
    h.native = reinterpret_cast<void*>(destroyed);
    EXPECT_EQ(static_cast<int>(kit.dev->attachSurface(h)),
              static_cast<int>(CtRhiError::kSurfaceNotAttached));
    // Off-screen path still functional after the failed attach.
    drawFrame(kit, 0, 0, 8, 8, packRgba(1, 2, 3, 255));
    EXPECT_EQ(static_cast<int>(kit.dev->present()), static_cast<int>(CtRhiError::kOk));
}

// --- RHI6 W2: two windows share one vertex upload ----------------------------
TEST_CASE(rhi6_gl_two_windows_share_vertex_upload)
{
    HWND a = createPresentWindow(32, 32);
    HWND b = createPresentWindow(32, 32);
    if (!a || !b) { s_headless = true; if (a) DestroyWindow(a); if (b) DestroyWindow(b); return; }
    int w = 0, h = 0, bw = 0, bh = 0;
    clientSize(a, w, h);
    clientSize(b, bw, bh);
    FrameKit kit = makeFrame(w, h);
    if (!kit.dev || w != bw || h != bh) {
        kit.dev.reset(); DestroyWindow(a); DestroyWindow(b); return;
    }
    CtRhiSurfaceId idA = crisp::rhi::kNoSurfaceId;
    CtRhiSurfaceId idB = crisp::rhi::kNoSurfaceId;
    EXPECT_EQ(static_cast<int>(registerWindow(*kit.dev, a, idA)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(registerWindow(*kit.dev, b, idB)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(idA != idB);
    EXPECT_EQ(kit.dev->registeredSurfaceCountForTest(), 2u);

    EXPECT_EQ(static_cast<int>(kit.dev->selectSurface(idA)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(kit.dev->activeSurface() == crisp::rhi::kPrimarySurfaceId);
    drawFrame(kit, 0, 0, w, h, packRgba(200, 100, 50, 255));
    EXPECT_EQ(kit.dev->uploadVerticesCallCountForTest(), 1u);
    CtRhiReadback rb;
    EXPECT_EQ(static_cast<int>(kit.dev->readRenderTarget(rb)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(rb.width, w);
    EXPECT_TRUE(rb.pixels != nullptr);
    const std::size_t rbBytes = rb.bytesPerRow * static_cast<std::size_t>(rb.height);
    const std::vector<std::uint8_t> baseline(rb.pixels, rb.pixels + rbBytes);
    EXPECT_EQ(kit.dev->blitColorTargetToBackbuffer(CtRhiRect{}), CtRhiError::kOk);
    EXPECT_EQ(static_cast<int>(kit.dev->present()), static_cast<int>(CtRhiError::kOk));

    EXPECT_EQ(static_cast<int>(kit.dev->selectSurface(idB)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(kit.dev->activeSurface() == idB);
    EXPECT_EQ(kit.dev->uploadVerticesCallCountForTest(), 1u);
    CtRhiReadback again;
    EXPECT_EQ(static_cast<int>(kit.dev->readRenderTarget(again)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(again.width, rb.width);
    EXPECT_EQ(again.height, rb.height);
    EXPECT_EQ(std::memcmp(again.pixels, baseline.data(), rbBytes), 0);
    EXPECT_EQ(kit.dev->blitColorTargetToBackbuffer(CtRhiRect{}), CtRhiError::kOk);
    EXPECT_EQ(static_cast<int>(kit.dev->present()), static_cast<int>(CtRhiError::kOk));
    kit.dev.reset();
    DestroyWindow(a);
    DestroyWindow(b);
}

// --- RHI6 W3: duplicate HWND reuses the existing target id ------------------
TEST_CASE(rhi6_gl_duplicate_window_reuses_id)
{
    HWND hwnd = createPresentWindow(32, 32);
    if (!hwnd) { s_headless = true; return; }
    FrameKit kit = makeFrame(32, 32);
    if (!kit.dev) { DestroyWindow(hwnd); return; }
    CtRhiSurfaceId first = crisp::rhi::kNoSurfaceId;
    CtRhiSurfaceId again = crisp::rhi::kNoSurfaceId;
    EXPECT_EQ(static_cast<int>(registerWindow(*kit.dev, hwnd, first)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(registerWindow(*kit.dev, hwnd, again)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(first == again);
    EXPECT_EQ(kit.dev->registeredSurfaceCountForTest(), 1u);
    kit.dev.reset();
    DestroyWindow(hwnd);
}

// --- RHI6 W4: kNoSurfaceId is an off-screen selection, not a release ---------
TEST_CASE(rhi6_gl_no_surface_selection)
{
    HWND hwnd = createPresentWindow(32, 32);
    if (!hwnd) { s_headless = true; return; }
    FrameKit kit = makeFrame(32, 32);
    if (!kit.dev) { DestroyWindow(hwnd); return; }
    CtRhiSurfaceId id = crisp::rhi::kNoSurfaceId;
    EXPECT_EQ(static_cast<int>(registerWindow(*kit.dev, hwnd, id)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(kit.dev->selectSurface(id)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(kit.dev->selectSurface(crisp::rhi::kNoSurfaceId)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(kit.dev->registeredSurfaceCountForTest(), 1u);
    EXPECT_EQ(kit.dev->blitColorTargetToBackbuffer(CtRhiRect{}), CtRhiError::kOk);
    EXPECT_EQ(static_cast<int>(kit.dev->present()), static_cast<int>(CtRhiError::kOk));
    kit.dev.reset();
    DestroyWindow(hwnd);
}

// --- RHI6 W6/W7: unregister, limit and failure rollback ----------------------
TEST_CASE(rhi6_gl_unregister_and_limit)
{
    HWND windows[5] = {};
    for (auto& hwnd : windows)
        hwnd = createPresentWindow(16, 16);
    if (!windows[0]) {
        s_headless = true;
        for (auto hwnd : windows) if (hwnd) DestroyWindow(hwnd);
        return;
    }
    FrameKit kit = makeFrame(16, 16);
    if (!kit.dev) {
        for (auto hwnd : windows) if (hwnd) DestroyWindow(hwnd);
        return;
    }
    CtRhiSurfaceId ids[5] = {};
    for (int i = 0; i < 4; ++i)
        EXPECT_EQ(static_cast<int>(registerWindow(*kit.dev, windows[i], ids[i])),
                  static_cast<int>(CtRhiError::kOk));
    CtRhiSurfaceId overflow = crisp::rhi::kPrimarySurfaceId;
    EXPECT_EQ(static_cast<int>(registerWindow(*kit.dev, windows[4], overflow)),
              static_cast<int>(CtRhiError::kResourceLimit));
    EXPECT_TRUE(overflow == crisp::rhi::kNoSurfaceId);
    CtRhiSurfaceId invalid = crisp::rhi::kPrimarySurfaceId;
    CtRhiSurfaceHandle bad;
    bad.native = reinterpret_cast<void*>(0x1234);
    EXPECT_EQ(static_cast<int>(kit.dev->registerSurface(bad, invalid)),
              static_cast<int>(CtRhiError::kSurfaceNotAttached));
    EXPECT_TRUE(invalid == crisp::rhi::kNoSurfaceId);
    EXPECT_EQ(static_cast<int>(kit.dev->unregisterSurface(ids[0])),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(kit.dev->registeredSurfaceCountForTest(), 3u);
    for (int i = 1; i < 4; ++i)
        EXPECT_EQ(static_cast<int>(kit.dev->unregisterSurface(ids[i])),
                  static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(kit.dev->registeredSurfaceCountForTest(), 0u);
    kit.dev.reset();
    EXPECT_EQ(CtRenderDeviceGl::liveDeviceCountForTest(), 0);
    for (auto hwnd : windows) if (hwnd) DestroyWindow(hwnd);
}

#endif // CRISP_RHI_OPENGL
