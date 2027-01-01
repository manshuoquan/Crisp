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

#if defined(CRISP_UI_X11)
#include "ui/platform/x11/ct_platform_window_x11.h"
#include "platform/ct_x11_window_handle.h"
#elif defined(CRISP_UI_WAYLAND)
#include "ui/platform/wayland/ct_platform_window_wayland.h"
#include "platform/ct_wayland_window_handle.h"
#else
#include <windows.h>
#endif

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

#if !defined(CRISP_UI_X11) && !defined(CRISP_UI_WAYLAND)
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
#endif

#if defined(CRISP_UI_X11)
using PresentWindow = std::unique_ptr<crisp::ui::CtPlatformWindowX11>;
crisp::platform::CtX11WindowHandle s_invalidHandle{};
#elif defined(CRISP_UI_WAYLAND)
using PresentWindow = std::unique_ptr<crisp::ui::CtPlatformWindowWayland>;
crisp::platform::CtWaylandWindowHandle s_invalidHandle{};
#else
using PresentWindow = HWND;
#endif

/// Create a visible test window. Returns nullptr when no desktop is available.
/// `sharedDisplay` (Wayland only) makes a secondary window bind globals on the
/// same wl_display as the primary window (docs/ui/17 D11 RHI6 rule).
PresentWindow createPresentWindow(int clientW, int clientH,
                                  void* sharedDisplay = nullptr) noexcept {
#if defined(CRISP_UI_X11)
    (void)sharedDisplay;
    auto window = std::make_unique<crisp::ui::CtPlatformWindowX11>(
        "rhi_gl_present_test", clientW, clientH);
    if (!window || window->isNull())
        return nullptr;
    window->show();
    return window;
#elif defined(CRISP_UI_WAYLAND)
    auto window = sharedDisplay != nullptr
        ? std::make_unique<crisp::ui::CtPlatformWindowWayland>(
              "rhi_gl_present_test", clientW, clientH, sharedDisplay)
        : std::make_unique<crisp::ui::CtPlatformWindowWayland>(
              "rhi_gl_present_test", clientW, clientH);
    if (!window || window->isNull())
        return nullptr;
    window->show();
    // The EGL wayland backend consumes a wl_egl_window*; create it lazily
    // before the first attach. Failure here is an environment condition.
    if (!window->ensureEglWindow())
        return nullptr;
    return window;
#else
    (void)sharedDisplay;
    if (!ensureWindowClass())
        return nullptr;
    RECT rc{0, 0, clientW, clientH};
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    PresentWindow hwnd = CreateWindowExW(
        0, kPresentWindowClass, L"rhi_gl_present_test", WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left,
        rc.bottom - rc.top, nullptr, nullptr, GetModuleHandleW(nullptr),
        nullptr);
    if (hwnd)
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    return hwnd;
#endif
}

CtRhiSurfaceHandle surfaceHandle(const PresentWindow& window) noexcept {
    CtRhiSurfaceHandle h;
#if defined(CRISP_UI_X11) || defined(CRISP_UI_WAYLAND)
    // X11 returns void*; Wayland returns const CtWaylandWindowHandle*.
    // The RHI keeps this as an opaque handle and never mutates through it,
    // so dropping constness is safe and mirrors the X11 getter's own cast.
    h.native = window
        ? const_cast<void*>(static_cast<const void*>(window->nativeHandle()))
        : nullptr;
#else
    h.native = reinterpret_cast<void*>(window);
#endif
    return h;
}

/// Attach a window to the device. Once window creation has succeeded, an
/// attach failure is a REAL failure (doc 13 section 7 / audit WARN): it must
/// be asserted, never converted to an environment skip.
CtRhiError attachWindow(CtRenderDeviceGl& dev,
                        const PresentWindow& window) noexcept {
    if (!window)
        return CtRhiError::kSurfaceNotAttached;
    const CtRhiError err = dev.attachSurface(surfaceHandle(window));
#if defined(CRISP_UI_WAYLAND)
    // Emit as a GitHub Actions workflow command so CI annotations carry the
    // concrete error; ci_step.sh only forwards EXPECT/FAILED patterns.
    std::fprintf(stderr, "::notice::[wayland-present] attachSurface -> %s (%d)\n",
                 crisp::rhi::toString(err), static_cast<int>(err));
#endif
    return err;
}

CtRhiError registerWindow(CtRenderDeviceGl& dev, const PresentWindow& window,
                          crisp::rhi::CtRhiSurfaceId& id) noexcept {
    if (!window)
        return CtRhiError::kSurfaceNotAttached;
    return dev.registerSurface(surfaceHandle(window), id);
}

CtRhiDeviceDesc presentDesc(int w, int h) noexcept {
    CtRhiDeviceDesc d;
    d.api = crisp::rhi::CtRhiApi::kOpenGL;
    d.surfaceSize = CtRhiSize{w, h};
    return d;
}

/// The CLIENT area is authoritative for present (doc 13 section 5.4).
void clientSize(const PresentWindow& window, int& w, int& h) noexcept {
#if defined(CRISP_UI_X11) || defined(CRISP_UI_WAYLAND)
    if (!window) {
        w = 0;
        h = 0;
        return;
    }
    const auto size = window->surfaceSize();
    w = size.width;
    h = size.height;
#else
    RECT rc{};
    GetClientRect(window, &rc);
    w = rc.right - rc.left;
    h = rc.bottom - rc.top;
#endif
}

void resizeWindow(const PresentWindow& window, int w, int h) noexcept {
#if defined(CRISP_UI_X11)
    if (window)
        window->resize(w, h);
#elif defined(CRISP_UI_WAYLAND)
    if (!window)
        return;
    window->resize(w, h);
    // No compositor-driven configure is available in the headless test, so a
    // real ack_configure would need a wire serial weston never sent. Drive the
    // pending configure through the window's pure-logic path: state and call
    // log update while native ack/resize/commit side effects are suppressed,
    // so no invalid protocol serial is emitted (docs/ui/17 D11).
    window->setNativeCallsDisabledForTest(true);
    window->applyConfigure(0, w, h);
    window->setNativeCallsDisabledForTest(false);
#else
    SetWindowPos(window, nullptr, 0, 0, w, h,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
#endif
}

void destroyWindow(PresentWindow& window) noexcept {
    if (!window)
        return;
#if defined(CRISP_UI_X11) || defined(CRISP_UI_WAYLAND)
    window.reset();
#else
    DestroyWindow(window);
    window = nullptr;
#endif
}

CtRhiSurfaceHandle invalidPresentHandle() noexcept {
    CtRhiSurfaceHandle h;
#if defined(CRISP_UI_X11)
    s_invalidHandle.m_generation = 1;
    s_invalidHandle.m_display = reinterpret_cast<void*>(0x1000);
    s_invalidHandle.m_window = 0;
    h.native = &s_invalidHandle;
#elif defined(CRISP_UI_WAYLAND)
    // Bad magic, null surface, low display address: rejected before any
    // wl object is dereferenced (docs/ui/17 D11).
    s_invalidHandle.m_generation = 1;
    s_invalidHandle.m_display = reinterpret_cast<void*>(0x1000);
    s_invalidHandle.m_surface = nullptr;
    s_invalidHandle.m_magic ^= 0x1u;
    h.native = &s_invalidHandle;
#else
    h.native = reinterpret_cast<void*>(0x1234);
#endif
    return h;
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
                   CtRhiPixelFormat format = CtRhiPixelFormat::kRgba8Unorm,
                   void* nativeDisplay = nullptr) noexcept {
    FrameKit kit;
    CtRhiError err = CtRhiError::kOk;
    kit.dev = CtRenderDeviceGl::create(presentDesc(w, h), err, nativeDisplay);
    if (!kit.dev) return kit;
    CtRhiTextureDesc td;
    td.width = w; td.height = h; td.format = format; td.renderTarget = true;
    kit.target = kit.dev->createTexture(td, err);
    crisp::rhi::CtRhiPipelineDesc pd;
    pd.colorFormat = format;
    kit.pipe = kit.dev->createPipeline(pd, err);
    return kit;
}

/// Window-present overload: injects the borrowed native display into device
/// creation (docs/ui/17 D10/D11). Off-screen P1/P2 cases keep calling
/// makeFrame() directly with the default nullptr display.
FrameKit makeFrameForWindow(const PresentWindow& window, int w, int h,
                            CtRhiPixelFormat format =
                                CtRhiPixelFormat::kRgba8Unorm) noexcept {
    void* nativeDisplay = nullptr;
#if defined(CRISP_UI_WAYLAND)
    if (window)
        nativeDisplay = window->nativeDisplay();
#else
    (void)window; // Win32/X11 backends obtain their display from the platform
#endif
    return makeFrame(w, h, format, nativeDisplay);
}

bool requireFrameKit(const FrameKit& kit) noexcept {
    EXPECT_TRUE(kit.dev != nullptr && kit.target != nullptr &&
                kit.pipe != nullptr);
    return kit.dev != nullptr && kit.target != nullptr && kit.pipe != nullptr;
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

/// Select a registered surface, optionally render one quad, read the target
/// back, then blit+present. Returns the target pixels for cross-surface
/// comparison. The second surface passes doDraw=false to prove the vertex
/// upload is shared (uploadVerticesCallCount stays at 1).
std::vector<std::uint8_t> renderSurfaceAndReadback(FrameKit& kit,
                                                   crisp::rhi::CtRhiSurfaceId id,
                                                   bool doDraw, int w, int h,
                                                   std::uint32_t rgba) noexcept {
    EXPECT_EQ(static_cast<int>(kit.dev->selectSurface(id)),
              static_cast<int>(CtRhiError::kOk));
    if (doDraw) {
        drawFrame(kit, 0, 0, w, h, rgba);
        EXPECT_EQ(kit.dev->uploadVerticesCallCountForTest(), 1u);
    }
    CtRhiReadback rb;
    EXPECT_EQ(static_cast<int>(kit.dev->readRenderTarget(rb)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(rb.width, w);
    EXPECT_TRUE(rb.pixels != nullptr);
    const std::size_t bytes = rb.bytesPerRow * static_cast<std::size_t>(rb.height);
    std::vector<std::uint8_t> pixels(rb.pixels, rb.pixels + bytes);
    EXPECT_EQ(kit.dev->blitColorTargetToBackbuffer(CtRhiRect{}), CtRhiError::kOk);
    EXPECT_EQ(static_cast<int>(kit.dev->present()), static_cast<int>(CtRhiError::kOk));
    return pixels;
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
    EXPECT_TRUE(dev != nullptr);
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
    EXPECT_TRUE(dev != nullptr);
    if (!dev) return;
    CtRhiSurfaceHandle nullHandle;
    EXPECT_EQ(static_cast<int>(dev->attachSurface(nullHandle)),
              static_cast<int>(CtRhiError::kSurfaceNotAttached));
    void* fakeAddresses[] = {
        reinterpret_cast<void*>(1),    // unaligned low address
        reinterpret_cast<void*>(0x100), // aligned but below handle threshold
        reinterpret_cast<void*>(0x1234),
    };
    for (void* address : fakeAddresses) {
        CtRhiSurfaceHandle fake;
        fake.native = address;
        EXPECT_EQ(static_cast<int>(dev->attachSurface(fake)),
                  static_cast<int>(CtRhiError::kSurfaceNotAttached));
    }
}

// --- P3: real window lifecycle + resize + detach ----------------------------
TEST_CASE(rhi_present_window_lifecycle)
{
    PresentWindow hwnd = createPresentWindow(64, 48);
    if (!hwnd) { s_headless = true; return; } // environment skip (not a failure)
    int cw = 0, ch = 0;
    clientSize(hwnd, cw, ch); // client area is authoritative (DPI scaling)

    FrameKit kit = makeFrameForWindow(hwnd, cw, ch);
    if (!requireFrameKit(kit)) { kit.dev.reset(); destroyWindow(hwnd); return; } // GL probe already handled
    // Window creation succeeded: attach failure is a real defect, not skip.
    EXPECT_EQ(static_cast<int>(attachWindow(*kit.dev, hwnd)),
              static_cast<int>(CtRhiError::kOk));
    drawFrame(kit, 4, 4, 16, 16, packRgba(200, 100, 50, 255));
    EXPECT_EQ(static_cast<int>(kit.dev->blitColorTargetToBackbuffer(CtRhiRect{})),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(kit.dev->present()), static_cast<int>(CtRhiError::kOk));

    // Resize the window; target must be rebuilt before blit.
    resizeWindow(hwnd, cw + 16, ch + 8);
    EXPECT_EQ(static_cast<int>(kit.dev->resizeTarget(cw + 16, ch + 8)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(kit.dev->blitColorTargetToBackbuffer(CtRhiRect{})),
              static_cast<int>(CtRhiError::kResourceLimit)); // stale target
    // Detach returns to off-screen semantics; device must be reset before
    // destroying the window (it borrows the HWND/DC).
    kit.dev->detachSurface();
    EXPECT_EQ(static_cast<int>(kit.dev->present()), static_cast<int>(CtRhiError::kOk));
    kit.dev.reset();
    destroyWindow(hwnd);
}

// --- P4: mirror direction via default-framebuffer glReadPixels --------------
TEST_CASE(rhi_present_mirror_direction)
{
    PresentWindow hwnd = createPresentWindow(32, 32);
    if (!hwnd) { s_headless = true; return; }
    int W = 0, H = 0;
    clientSize(hwnd, W, H);

    FrameKit kit = makeFrameForWindow(hwnd, W, H);
    if (!requireFrameKit(kit)) { kit.dev.reset(); destroyWindow(hwnd); return; }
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
    destroyWindow(hwnd);
}

// --- RHI7/T5: an sRGB target keeps the exact same 1-v present mirror --------
TEST_CASE(rhi7_present_mirror_direction_srgb)
{
    PresentWindow hwnd = createPresentWindow(32, 32);
    if (!hwnd) { s_headless = true; return; }
    int W = 0, H = 0;
    clientSize(hwnd, W, H);

    FrameKit kit = makeFrameForWindow(hwnd, W, H,
                                      CtRhiPixelFormat::kRgba8UnormSrgb);
    if (!requireFrameKit(kit)) { kit.dev.reset(); destroyWindow(hwnd); return; }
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
    destroyWindow(hwnd);
}

// --- P5: target size mismatch is refused ------------------------------------
TEST_CASE(rhi_present_size_mismatch)
{
    constexpr int W = 32, H = 32;
    PresentWindow hwnd = createPresentWindow(W, H);
    if (!hwnd) { s_headless = true; return; }

    FrameKit kit = makeFrameForWindow(hwnd, W, H);
    if (!requireFrameKit(kit)) { kit.dev.reset(); destroyWindow(hwnd); return; }
    EXPECT_EQ(static_cast<int>(attachWindow(*kit.dev, hwnd)),
              static_cast<int>(CtRhiError::kOk));
    // Create a target of the WRONG size (16x16 vs window 32x32).
    CtRhiError err = CtRhiError::kOk;
    CtRhiTextureDesc td;
    td.width = 16; td.height = 16; td.renderTarget = true;
    auto smallTex = kit.dev->createTexture(td, err);
    EXPECT_TRUE(smallTex != nullptr);
    if (!smallTex) { kit.dev.reset(); destroyWindow(hwnd); return; }
    kit.dev->beginFrame(smallTex.get());
    kit.dev->endFrame();
    EXPECT_EQ(static_cast<int>(kit.dev->blitColorTargetToBackbuffer(CtRhiRect{})),
              static_cast<int>(CtRhiError::kTargetSizeInvalid));
    kit.dev.reset();
    destroyWindow(hwnd);
}

// --- P6: failed attach leaves the device fully usable off-screen ------------
TEST_CASE(rhi_present_failed_attach_leaves_no_residue)
{
    // Use a deterministically invalid native handle to force a failure, then
    // verify off-screen rendering still works.
    PresentWindow hwnd = createPresentWindow(16, 16);
    if (!hwnd) { s_headless = true; return; }
    FrameKit kit = makeFrameForWindow(hwnd, 16, 16);
    if (!requireFrameKit(kit)) { kit.dev.reset(); destroyWindow(hwnd); return; }
    // D11: keep the window alive until the device is released. `kit` is
    // declared after `hwnd`, so RAII destroys the device first, then the
    // window that owns the wl_display its EGLDisplay was created from.
    CtRhiSurfaceHandle h = invalidPresentHandle();
    EXPECT_EQ(static_cast<int>(kit.dev->attachSurface(h)),
              static_cast<int>(CtRhiError::kSurfaceNotAttached));
    // Off-screen path still functional after the failed attach.
    drawFrame(kit, 0, 0, 8, 8, packRgba(1, 2, 3, 255));
    EXPECT_EQ(static_cast<int>(kit.dev->present()), static_cast<int>(CtRhiError::kOk));
}

// --- RHI6 W2: two windows share one vertex upload ----------------------------
TEST_CASE(rhi6_gl_two_windows_share_vertex_upload)
{
    PresentWindow a = createPresentWindow(32, 32);
#if defined(CRISP_UI_WAYLAND)
    // D11: the second window binds its wl_surface on the SAME display that
    // the device will use, so its wl_egl_window matches the EGLDisplay.
    PresentWindow b = a ? createPresentWindow(32, 32, a->nativeDisplay())
                        : PresentWindow{};
#else
    PresentWindow b = createPresentWindow(32, 32);
#endif
    if (!a || !b) { s_headless = true; if (b) destroyWindow(b); if (a) destroyWindow(a); return; }
#if defined(CRISP_UI_WAYLAND)
    EXPECT_EQ(a->nativeDisplay(), b->nativeDisplay());
#endif
    int w = 0, h = 0, bw = 0, bh = 0;
    clientSize(a, w, h);
    clientSize(b, bw, bh);
    // Both windows share one display from the first window (docs/ui/17 D11).
    FrameKit kit = makeFrameForWindow(a, w, h);
    if (!requireFrameKit(kit)) {
        kit.dev.reset(); destroyWindow(b); destroyWindow(a); return;
    }
    EXPECT_EQ(w, bw);
    EXPECT_EQ(h, bh);
    if (w != bw || h != bh) {
        kit.dev.reset(); destroyWindow(b); destroyWindow(a); return;
    }
    CtRhiSurfaceId idA = crisp::rhi::kNoSurfaceId;
    CtRhiSurfaceId idB = crisp::rhi::kNoSurfaceId;
    EXPECT_EQ(static_cast<int>(registerWindow(*kit.dev, a, idA)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(registerWindow(*kit.dev, b, idB)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(idA != idB);
    EXPECT_EQ(kit.dev->registeredSurfaceCountForTest(), 2u);

    const std::vector<std::uint8_t> baseline =
        renderSurfaceAndReadback(kit, idA, true, w, h,
                                 packRgba(200, 100, 50, 255));
    EXPECT_TRUE(kit.dev->activeSurface() == crisp::rhi::kPrimarySurfaceId);

    const std::vector<std::uint8_t> again =
        renderSurfaceAndReadback(kit, idB, false, w, h,
                                 packRgba(200, 100, 50, 255));
    EXPECT_TRUE(kit.dev->activeSurface() == idB);
    EXPECT_EQ(kit.dev->uploadVerticesCallCountForTest(), 1u); // shared upload
    EXPECT_EQ(again.size(), baseline.size());
    EXPECT_EQ(std::memcmp(again.data(), baseline.data(), baseline.size()), 0);
    kit.dev.reset();
    // b borrows a's display: destroy the borrower first, the owner last.
    destroyWindow(b);
    destroyWindow(a);
}

// --- RHI6 W3: duplicate HWND reuses the existing target id ------------------
TEST_CASE(rhi6_gl_duplicate_window_reuses_id)
{
    PresentWindow hwnd = createPresentWindow(32, 32);
    if (!hwnd) { s_headless = true; return; }
    FrameKit kit = makeFrameForWindow(hwnd, 32, 32);
    if (!requireFrameKit(kit)) { kit.dev.reset(); destroyWindow(hwnd); return; }
    CtRhiSurfaceId first = crisp::rhi::kNoSurfaceId;
    CtRhiSurfaceId again = crisp::rhi::kNoSurfaceId;
    EXPECT_EQ(static_cast<int>(registerWindow(*kit.dev, hwnd, first)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(registerWindow(*kit.dev, hwnd, again)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(first == again);
    EXPECT_EQ(kit.dev->registeredSurfaceCountForTest(), 1u);
    kit.dev.reset();
    destroyWindow(hwnd);
}

// --- RHI6 W4: kNoSurfaceId is an off-screen selection, not a release ---------
TEST_CASE(rhi6_gl_no_surface_selection)
{
    PresentWindow hwnd = createPresentWindow(32, 32);
    if (!hwnd) { s_headless = true; return; }
    FrameKit kit = makeFrameForWindow(hwnd, 32, 32);
    if (!requireFrameKit(kit)) { kit.dev.reset(); destroyWindow(hwnd); return; }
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
    destroyWindow(hwnd);
}

// --- RHI6 W6/W7: unregister, limit and failure rollback ----------------------
TEST_CASE(rhi6_gl_unregister_and_limit)
{
    PresentWindow windows[5] = {};
    for (int i = 0; i < 5; ++i) {
#if defined(CRISP_UI_WAYLAND)
        // D11: every surface registered on one device must come from the
        // same wl_display (registerSurface -> eglCreateWindowSurface).
        void* shared = (i == 0 || !windows[0]) ? nullptr
                                               : windows[0]->nativeDisplay();
        windows[i] = createPresentWindow(16, 16, shared);
#else
        windows[i] = createPresentWindow(16, 16);
#endif
    }
    if (!windows[0]) {
        s_headless = true;
        for (int i = 4; i >= 0; --i) if (windows[i]) destroyWindow(windows[i]);
        return;
    }
    FrameKit kit = makeFrameForWindow(windows[0], 16, 16);
    if (!requireFrameKit(kit)) {
        kit.dev.reset();
        for (int i = 4; i >= 0; --i) if (windows[i]) destroyWindow(windows[i]);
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
    // Borrowers first (index 4..1); windows[0] owns the shared display.
    for (int i = 4; i >= 0; --i) if (windows[i]) destroyWindow(windows[i]);
}

#endif // CRISP_RHI_OPENGL
