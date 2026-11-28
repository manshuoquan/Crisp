// test_rhi_d3d11.cpp - D3D11 backend tests (crisp::rhi, RHI2/RHI3).
//
// The headline RHI2 acceptance item (docs/ui/11-rhi-architecture.md section
// 11): the SAME solid-rect command stream rendered by D3D11 and by the CPU
// reference device must be pixel-identical. Only opaque solid fills are
// compared (G1 scope: no text, no sub-opaque alpha, no MSAA).
//
// RHI3 (section 11 acceptance): the real-window swap chain + present. The
// suite binds a real hidden Win32 window (a plain CreateWindowExW - the RHI
// only needs the HWND) and drives a frame through blit/present, then checks
// the resize/detach path. Swap chains need an interactive desktop (WARP
// chains fail on RDP/CI); when none can be created the test verifies only
// the guarded error path.
//
// NO-GPU SAFETY: the whole suite is guarded by a device probe. If no D3D11
// device can be created (remote session, CI without WARP) the tests SKIP and
// the binary returns 77, which ctest reports as "Skipped", not "Failed".
//
// Hand-written test doubles, no mock framework (project rule).

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#ifdef _WIN32
#include <windows.h> // HWND for the RHI3 window swap-chain tests
#endif

#include "rhi/ct_render_device.h"
#include "rhi/ct_render_device_ref.h"

#ifdef CRISP_RHI_D3D11
#include "rhi/d3d11/ct_render_device_d3d11.h"
#endif

#include "test_harness.h"

using crisp::rhi::CtRenderDevice;
using crisp::rhi::CtRenderDeviceRef;
using crisp::rhi::CtRhiApi;
using crisp::rhi::CtRhiDeviceDesc;
using crisp::rhi::CtRhiDrawCmd;
using crisp::rhi::CtRhiError;
using crisp::rhi::CtRhiFeature;
using crisp::rhi::CtRhiPipeline;
using crisp::rhi::CtRhiPipelineDesc;
using crisp::rhi::CtRhiPixelFormat;
using crisp::rhi::CtRhiReadback;
using crisp::rhi::CtRhiRect;
using crisp::rhi::CtRhiSize;
using crisp::rhi::CtRhiSurfaceHandle;
using crisp::rhi::CtRhiSurfaceId;
using crisp::rhi::CtRhiTexture;
using crisp::rhi::CtRhiTextureDesc;
using crisp::rhi::CtRhiVertex;
using crisp::rhi::kMaxVertices;

namespace {

constexpr std::uint32_t packRgba(std::uint8_t r, std::uint8_t g, std::uint8_t b,
                                 std::uint8_t a) {
    return static_cast<std::uint32_t>(r) |
           (static_cast<std::uint32_t>(g) << 8) |
           (static_cast<std::uint32_t>(b) << 16) |
           (static_cast<std::uint32_t>(a) << 24);
}

void makeQuad(CtRhiVertex out[6], int x, int y, int w, int h,
              std::uint32_t rgba) {
    const float fx = static_cast<float>(x);
    const float fy = static_cast<float>(y);
    const float fx1 = static_cast<float>(x + w);
    const float fy1 = static_cast<float>(y + h);
    const CtRhiVertex tl{fx, fy, 0, 0, rgba};
    const CtRhiVertex tr{fx1, fy, 0, 0, rgba};
    const CtRhiVertex br{fx1, fy1, 0, 0, rgba};
    const CtRhiVertex bl{fx, fy1, 0, 0, rgba};
    out[0] = tl;
    out[1] = tr;
    out[2] = br;
    out[3] = tl;
    out[4] = br;
    out[5] = bl;
}

#ifdef CRISP_RHI_D3D11
#ifdef _WIN32
/// Create a hidden Win32 window for the swap-chain tests. The RHI only
/// needs the HWND; UI3's CtPlatformWindow is a separate library this test
/// target deliberately does not link (the D3D11 target links only
/// crisp::rhi, so a plain CreateWindowExW keeps the suite self-contained).
///
/// `width`/`height` are the DESIRED CLIENT area: the window frame is sized
/// with AdjustWindowRect so the swap chain (which uses GetClientRect, see
/// ct_render_device_d3d11.cpp swapChainSize) sees exactly width x height.
HWND createHiddenTestWindow(int width, int height) {
    static const bool s_dpiAware = [] {
        // A DPI-unaware process gets a hidden window's client area scaled
        // by the monitor DPI (e.g. 96 -> 144), so the client size would NOT
        // match width/height. Opt out of virtualization once so
        // AdjustWindowRect is exact. Must run before any window exists.
        // Loaded dynamically: MinGW 8.1's winuser.h gates the function
        // behind WINVER >= 0x0600, which this target does not set. The
        // FARPROC -> SetProcessDPIAwareFn cast trips -Wcast-function-type;
        // this is the standard pattern for late-bound system APIs (the
        // alternative is raising WINVER project-wide, which is worse).
        using SetProcessDPIAwareFn = BOOL(WINAPI*)();
        const HMODULE user32 = GetModuleHandleW(L"user32.dll");
        if (!user32)
            return false;
        const auto fn = reinterpret_cast<SetProcessDPIAwareFn>(
            GetProcAddress(user32, "SetProcessDPIAware"));
        return fn != nullptr && fn() != 0;
    }();
    (void)s_dpiAware;

    static const wchar_t kClassName[] = L"CRISP_RHI_D3D11_TEST_WINDOW";
    static bool s_registered = [] {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kClassName;
        wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); // arrow
        return RegisterClassExW(&wc) != 0;
    }();
    (void)s_registered;

    // Frame the request so the CLIENT area is exactly width x height.
    RECT rc{0, 0, width, height};
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowExW(
        0, kClassName, L"rhi_d3d11_test", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
        CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top, nullptr,
        nullptr, GetModuleHandleW(nullptr), nullptr);
    // A fully hidden window makes DXGI's flip-model Present report
    // DXGI_ERROR_DEVICE_REMOVED (0x887A0001) on some drivers: the desktop
    // has no surface for it. Show the window without activating it, so the
    // swap chain has a real target while the test never steals focus.
    if (hwnd)
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    return hwnd;
}
#endif // _WIN32

#endif

} // namespace

#ifdef CRISP_RHI_D3D11

namespace {

struct MultiWindowKit {
    HWND a = nullptr;
    HWND b = nullptr;
    int w = 0;
    int h = 0;
    std::unique_ptr<crisp::rhi::CtRenderDeviceD3D11> dev;
    std::unique_ptr<crisp::rhi::CtRhiTexture> target;
    std::unique_ptr<crisp::rhi::CtRhiPipeline> pipe;

    ~MultiWindowKit() {
        dev.reset();
        if (a) DestroyWindow(a);
        if (b) DestroyWindow(b);
    }
};

void makeMultiWindowKit(MultiWindowKit& kit) noexcept {
    kit.a = createHiddenTestWindow(32, 32);
    kit.b = createHiddenTestWindow(32, 32);
    if (!kit.a || !kit.b)
        return;
    RECT ca{}, cb{};
    GetClientRect(kit.a, &ca);
    GetClientRect(kit.b, &cb);
    kit.w = ca.right - ca.left;
    kit.h = ca.bottom - ca.top;
    if (kit.w <= 0 || kit.h <= 0 || kit.w != cb.right - cb.left ||
        kit.h != cb.bottom - cb.top)
        return;

    CtRhiError err = CtRhiError::kOk;
    CtRhiDeviceDesc desc;
    desc.api = CtRhiApi::kD3D11;
    desc.surfaceSize = CtRhiSize{kit.w, kit.h};
    kit.dev = crisp::rhi::CtRenderDeviceD3D11::create(desc, err);
    if (!kit.dev)
        return;
    CtRhiTextureDesc td;
    td.width = kit.w;
    td.height = kit.h;
    td.renderTarget = true;
    kit.target = kit.dev->createTexture(td, err);
    kit.pipe = kit.dev->createPipeline(CtRhiPipelineDesc{}, err);
}

bool captureRenderTargetBytes(
    crisp::rhi::CtRenderDeviceD3D11& dev,
    std::vector<std::uint8_t>& bytes) noexcept {
    crisp::rhi::CtRhiReadback rb;
    if (dev.readRenderTarget(rb) != CtRhiError::kOk || rb.pixels == nullptr)
        return false;
    const std::size_t n = rb.bytesPerRow * static_cast<std::size_t>(rb.height);
    bytes.assign(rb.pixels, rb.pixels + n);
    return true;
}

struct Fill {
    int x, y, w, h;
    std::uint32_t rgba;
};

/// Render one opaque fill stream through any RHI device (RHI7 T4).
void renderFillStream(CtRenderDevice& dev, CtRhiTexture* target,
                      CtRhiPipeline* pipe, const Fill* fills,
                      std::size_t count, int width, int height) noexcept {
    EXPECT_EQ(static_cast<int>(dev.beginFrame(target)),
              static_cast<int>(CtRhiError::kOk));
    for (std::size_t i = 0; i < count; ++i) {
        CtRhiVertex quad[6];
        makeQuad(quad, fills[i].x, fills[i].y, fills[i].w, fills[i].h,
                 fills[i].rgba);
        EXPECT_EQ(static_cast<int>(dev.uploadVertices(quad, 6)),
                  static_cast<int>(CtRhiError::kOk));
        CtRhiDrawCmd cmd;
        cmd.pipeline = pipe;
        cmd.vertexCount = 6;
        cmd.scissor = CtRhiRect{0, 0, width, height};
        dev.draw(&cmd, 1);
    }
    EXPECT_EQ(static_cast<int>(dev.endFrame()),
              static_cast<int>(CtRhiError::kOk));
}

/// One RGBA pixel from a readback view.
void readbackPixel(const CtRhiReadback& rb, int x, int y,
                   std::uint8_t out[4]) noexcept {
    const std::size_t idx = static_cast<std::size_t>(y) * rb.bytesPerRow +
                            static_cast<std::size_t>(x) * 4u;
    std::memcpy(out, rb.pixels + idx, 4);
}

/// Byte-for-byte difference count between GPU readback and CPU reference.
int countPixelMismatches(const CtRhiReadback& rb, const std::uint8_t* cpu,
                         int width, int height) noexcept {
    int mismatches = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const std::size_t gpuIdx =
                static_cast<std::size_t>(y) * rb.bytesPerRow +
                static_cast<std::size_t>(x) * 4u;
            const std::size_t cpuIdx =
                (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                 static_cast<std::size_t>(x)) * 4u;
            if (std::memcmp(rb.pixels + gpuIdx, cpu + cpuIdx, 4) != 0)
                ++mismatches;
        }
    }
    return mismatches;
}

} // namespace

TEST_CASE(rhi_d3d11_window_swapchain_lifecycle)
{
    // RHI3 acceptance (docs/ui/11-rhi-architecture.md section 11): the
    // real-window swap chain + present. This test binds a real hidden Win32
    // window (the RHI only needs the HWND - UI3's CtPlatformWindow is a
    // separate library the test target deliberately does not link) and
    // drives the full lifecycle: attach -> frame -> blit -> present ->
    // resize -> detach. When no interactive desktop exists (RDP/CI, WARP
    // chains fail) the swap-chain creation path reports kSwapChainFailure
    // and the test verifies only the guarded error path, never failing.
    const int W = 64;
    const int H = 48;

    // --- off-screen guards first: no window attached ---------------------
    {
        CtRhiError err = CtRhiError::kOk;
        CtRhiDeviceDesc desc;
        desc.api = CtRhiApi::kD3D11;
        desc.surfaceSize = CtRhiSize{W, H};
        auto dev = crisp::rhi::CtRenderDeviceD3D11::create(desc, err);
        EXPECT_TRUE(dev != nullptr);
        if (!dev)
            return;

        // Without a surface both the blit and the present are no-ops.
        EXPECT_EQ(static_cast<int>(dev->blitColorTargetToBackbuffer(
                      CtRhiRect{0, 0, W, H})),
                  static_cast<int>(CtRhiError::kOk));
        EXPECT_EQ(static_cast<int>(dev->present()),
                  static_cast<int>(CtRhiError::kOk));
    }

    // --- invalid handle must be refused -----------------------------------
    {
        CtRhiError err = CtRhiError::kOk;
        CtRhiDeviceDesc desc;
        desc.api = CtRhiApi::kD3D11;
        desc.surfaceSize = CtRhiSize{W, H};
        auto dev = crisp::rhi::CtRenderDeviceD3D11::create(desc, err);
        EXPECT_TRUE(dev != nullptr);
        if (!dev)
            return;

        const CtRhiSurfaceHandle bad{
            reinterpret_cast<void*>(static_cast<std::intptr_t>(0x1234))};
        EXPECT_EQ(static_cast<int>(dev->attachSurface(bad)),
                  static_cast<int>(CtRhiError::kSurfaceNotAttached));
    }

    // --- the real window path ---------------------------------------------
    HWND hwnd = createHiddenTestWindow(W, H);
    EXPECT_TRUE(hwnd != nullptr);
    if (!hwnd) {
        std::printf("  SKIP: no window can be created (headless session)\n");
        return; // the guards above still ran; skip the present path
    }

    // The swap chain is sized from the CURRENT client area (the RHI reads
    // GetClientRect), and DPI virtualization can adjust a hidden window's
    // frame. Query the real client size and drive every target from it.
    RECT client{};
    GetClientRect(hwnd, &client);
    const int SW = client.right - client.left;
    const int SH = client.bottom - client.top;
    std::printf("  window client: %dx%d (requested %dx%d)\n", SW, SH, W, H);

    CtRhiError err = CtRhiError::kOk;
    CtRhiDeviceDesc desc;
    desc.api = CtRhiApi::kD3D11;
    desc.surfaceSize = CtRhiSize{SW, SH};
    desc.swapInterval = 1; // VSync; verifies the stored swapInterval path
    auto dev = crisp::rhi::CtRenderDeviceD3D11::create(desc, err);
    EXPECT_TRUE(dev != nullptr);
    if (!dev) {
        DestroyWindow(hwnd);
        return;
    }

    CtRhiTextureDesc td;
    td.width = SW;
    td.height = SH;
    td.renderTarget = true;
    auto target = dev->createTexture(td, err);
    EXPECT_TRUE(target != nullptr);
    auto pipe = dev->createPipeline(CtRhiPipelineDesc{}, err);
    EXPECT_TRUE(pipe != nullptr);
    if (!target || !pipe) {
        DestroyWindow(hwnd);
        return;
    }

    const CtRhiSurfaceHandle handle{reinterpret_cast<void*>(hwnd)};
    const CtRhiError attachErr = dev->attachSurface(handle);
    EXPECT_TRUE(attachErr == CtRhiError::kOk ||
                attachErr == CtRhiError::kSwapChainFailure);
    if (attachErr != CtRhiError::kOk) {
        std::printf(
            "  SKIP: swap chain unavailable (no interactive desktop)\n");
        dev->detachSurface(); // idempotent; releases the chain before the window dies
        DestroyWindow(hwnd);
        return;
    }

    // Drive one frame into the persistent color target, then blit+present.
    EXPECT_EQ(static_cast<int>(dev->beginFrame(target.get())),
              static_cast<int>(CtRhiError::kOk));
    {
        CtRhiVertex quad[6];
        makeQuad(quad, 4, 4, 8, 6, packRgba(10, 20, 30, 255));
        EXPECT_EQ(static_cast<int>(dev->uploadVertices(quad, 6)),
                  static_cast<int>(CtRhiError::kOk));
        CtRhiDrawCmd cmd;
        cmd.pipeline = pipe.get();
        cmd.vertexCount = 6;
        cmd.scissor = CtRhiRect{0, 0, SW, SH};
        dev->draw(&cmd, 1);
    }
    EXPECT_EQ(static_cast<int>(dev->endFrame()),
              static_cast<int>(CtRhiError::kOk));

    // §5.0/§4.6 contract: the blit source is the persistent target and MUST
    // match the swap chain size. A mismatched target is refused before any
    // copy (audit WARN-1 rev.1): drive a small off-size target through
    // beginFrame and expect kTargetSizeInvalid from the blit.
    {
        CtRhiTextureDesc mismatched = td;
        mismatched.width = SW + 1;
        mismatched.height = SH + 1;
        CtRhiError merr = CtRhiError::kOk;
        auto offTarget = dev->createTexture(mismatched, merr);
        EXPECT_TRUE(offTarget != nullptr);
        if (offTarget) {
            EXPECT_EQ(static_cast<int>(dev->beginFrame(offTarget.get())),
                      static_cast<int>(CtRhiError::kOk));
            EXPECT_EQ(static_cast<int>(dev->endFrame()),
                      static_cast<int>(CtRhiError::kOk));
            EXPECT_EQ(static_cast<int>(
                          dev->blitColorTargetToBackbuffer(
                              CtRhiRect{0, 0, SW + 1, SH + 1})),
                      static_cast<int>(CtRhiError::kTargetSizeInvalid));
        }
    }
    // Restore the real target for the actual blit below.
    EXPECT_EQ(static_cast<int>(dev->beginFrame(target.get())),
              static_cast<int>(CtRhiError::kOk));
    {
        CtRhiVertex quad[6];
        makeQuad(quad, 4, 4, 8, 6, packRgba(10, 20, 30, 255));
        EXPECT_EQ(static_cast<int>(dev->uploadVertices(quad, 6)),
                  static_cast<int>(CtRhiError::kOk));
        CtRhiDrawCmd cmd;
        cmd.pipeline = pipe.get();
        cmd.vertexCount = 6;
        cmd.scissor = CtRhiRect{0, 0, SW, SH};
        dev->draw(&cmd, 1);
    }
    EXPECT_EQ(static_cast<int>(dev->endFrame()),
              static_cast<int>(CtRhiError::kOk));

    EXPECT_EQ(static_cast<int>(dev->blitColorTargetToBackbuffer(
                  CtRhiRect{4, 4, 8, 6})),
              static_cast<int>(CtRhiError::kOk));
    {
        const CtRhiError presentErr = dev->present();
        std::printf("  present#1 -> %d (kOk=%d)\n",
                    static_cast<int>(presentErr),
                    static_cast<int>(CtRhiError::kOk));
        EXPECT_EQ(static_cast<int>(presentErr),
                  static_cast<int>(CtRhiError::kOk));
    }

    // Resize: the window drives the new chain size (the RHI reads the
    // CURRENT client area in recreateSwapChain), so first grow the window
    // itself, then resize the device and supply a fresh target of the new
    // size before the next blit.
    const int W2 = SW + 4;
    const int H2 = SH + 4;
    RECT rc2{0, 0, W2, H2};
    AdjustWindowRect(&rc2, WS_OVERLAPPEDWINDOW, FALSE);
    SetWindowPos(hwnd, nullptr, 0, 0, rc2.right - rc2.left,
                 rc2.bottom - rc2.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    EXPECT_EQ(static_cast<int>(dev->resizeTarget(W2, H2)),
              static_cast<int>(CtRhiError::kOk));
    // The swap chain follows the CURRENT client area; read the exact size
    // and build the next target from it.
    RECT client2{};
    GetClientRect(hwnd, &client2);
    const int SW2 = client2.right - client2.left;
    const int SH2 = client2.bottom - client2.top;
    std::printf("  window client after resize: %dx%d (requested %dx%d)\n",
                SW2, SH2, W2, H2);
    CtRhiTextureDesc td2;
    td2.width = SW2;
    td2.height = SH2;
    td2.renderTarget = true;
    auto target2 = dev->createTexture(td2, err);
    EXPECT_TRUE(target2 != nullptr);
    if (!target2) {
        dev->detachSurface(); // the chain references hwnd; release it first
        DestroyWindow(hwnd);
        return;
    }
    EXPECT_EQ(static_cast<int>(dev->beginFrame(target2.get())),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev->endFrame()),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev->blitColorTargetToBackbuffer(
                  CtRhiRect{0, 0, SW2, SH2})),
              static_cast<int>(CtRhiError::kOk));
    {
        const CtRhiError presentErr = dev->present();
        std::printf("  present#2 -> %d (kOk=%d)\n",
                    static_cast<int>(presentErr),
                    static_cast<int>(CtRhiError::kOk));
        EXPECT_EQ(static_cast<int>(presentErr),
                  static_cast<int>(CtRhiError::kOk));
    }

    dev->detachSurface();
    // After detach the window is gone: blit/present become no-ops again.
    EXPECT_EQ(static_cast<int>(dev->blitColorTargetToBackbuffer(
                  CtRhiRect{0, 0, W, H})),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev->present()),
              static_cast<int>(CtRhiError::kOk));

    DestroyWindow(hwnd);
}

TEST_CASE(rhi_d3d11_creates_a_device_and_reports_capabilities)
{
    CtRhiError err = CtRhiError::kOk;
    CtRhiDeviceDesc desc;
    desc.api = CtRhiApi::kD3D11;
    desc.surfaceSize = CtRhiSize{64, 48};
    auto dev = crisp::rhi::CtRenderDeviceD3D11::create(desc, err);
    EXPECT_TRUE(dev != nullptr);
    if (!dev)
        return;
    EXPECT_EQ(static_cast<int>(err), static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev->api()), static_cast<int>(CtRhiApi::kD3D11));
    EXPECT_TRUE(dev->supports(CtRhiFeature::kTextureReadback));
    EXPECT_FALSE(dev->supports(CtRhiFeature::kMsaa));
}

TEST_CASE(rhi_d3d11_rejects_a_zero_sized_target)
{
    CtRhiError err = CtRhiError::kOk;
    CtRhiDeviceDesc desc;
    desc.api = CtRhiApi::kD3D11;
    desc.surfaceSize = CtRhiSize{0, 16};
    auto dev = crisp::rhi::CtRenderDeviceD3D11::create(desc, err);
    EXPECT_TRUE(dev == nullptr);
    EXPECT_EQ(static_cast<int>(err),
              static_cast<int>(CtRhiError::kTargetSizeInvalid));
}

TEST_CASE(rhi_d3d11_draws_an_exact_pixel_rect)
{
    const int W = 64;
    const int H = 48;
    CtRhiError err = CtRhiError::kOk;
    CtRhiDeviceDesc desc;
    desc.api = CtRhiApi::kD3D11;
    desc.surfaceSize = CtRhiSize{W, H};
    auto dev = crisp::rhi::CtRenderDeviceD3D11::create(desc, err);
    if (!dev)
        return; // probe guarded at the entry point

    CtRhiTextureDesc td;
    td.width = W;
    td.height = H;
    td.renderTarget = true;
    auto target = dev->createTexture(td, err);
    EXPECT_TRUE(target != nullptr);
    auto pipe = dev->createPipeline(CtRhiPipelineDesc{}, err);
    EXPECT_TRUE(pipe != nullptr);
    if (!target || !pipe)
        return;

    // Clear the target first so "untouched" is well defined.
    EXPECT_EQ(static_cast<int>(dev->beginFrame(target.get())),
              static_cast<int>(CtRhiError::kOk));
    {
        // A full-surface clear quad in black.
        CtRhiVertex clear[6];
        makeQuad(clear, 0, 0, W, H, packRgba(0, 0, 0, 255));
        EXPECT_EQ(static_cast<int>(dev->uploadVertices(clear, 6)),
                  static_cast<int>(CtRhiError::kOk));
        CtRhiDrawCmd c;
        c.pipeline = pipe.get();
        c.vertexCount = 6;
        c.scissor = CtRhiRect{0, 0, W, H};
        dev->draw(&c, 1);
    }

    // A 4x3 red rect at (10, 5).
    CtRhiVertex quad[6];
    makeQuad(quad, 10, 5, 4, 3, packRgba(200, 100, 50, 255));
    EXPECT_EQ(static_cast<int>(dev->uploadVertices(quad, 6)),
              static_cast<int>(CtRhiError::kOk));
    CtRhiDrawCmd cmd;
    cmd.pipeline = pipe.get();
    cmd.vertexCount = 6;
    cmd.scissor = CtRhiRect{0, 0, W, H};
    dev->draw(&cmd, 1);
    EXPECT_EQ(static_cast<int>(dev->endFrame()),
              static_cast<int>(CtRhiError::kOk));

    CtRhiReadback rb;
    EXPECT_EQ(static_cast<int>(dev->readRenderTarget(rb)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(rb.pixels != nullptr);
    EXPECT_EQ(rb.width, W);
    EXPECT_EQ(rb.height, H);
    if (!rb.pixels)
        return;

    const auto pixel = [&](int x, int y, std::uint8_t out[4]) {
        const std::size_t idx =
            static_cast<std::size_t>(y) * rb.bytesPerRow +
            static_cast<std::size_t>(x) * 4u;
        std::memcpy(out, rb.pixels + idx, 4);
    };
    std::uint8_t px[4];
    pixel(10, 5, px);
    EXPECT_EQ(px[0], 200);
    EXPECT_EQ(px[1], 100);
    EXPECT_EQ(px[2], 50);
    pixel(13, 7, px); // last covered pixel
    EXPECT_EQ(px[0], 200);
    pixel(14, 7, px); // one past the right edge: still the clear colour
    EXPECT_EQ(px[0], 0);
    pixel(13, 8, px); // one past the bottom edge
    EXPECT_EQ(px[0], 0);
}

TEST_CASE(rhi_d3d11_matches_the_reference_for_a_solid_tree)
{
    // THE RHI2 headline: GPU output == CPU reference output, pixel for pixel.
    const int W = 64;
    const int H = 48;
    CtRhiError err = CtRhiError::kOk;

    // --- command stream (opaque solid fills only, G1 scope) ---
    struct Fill {
        int x, y, w, h;
        std::uint32_t rgba;
    };
    const Fill fills[] = {
        {0, 0, W, H, packRgba(240, 240, 240, 255)},
        {4, 4, 20, 10, packRgba(200, 40, 40, 255)},
        {30, 6, 16, 16, packRgba(40, 200, 40, 255)},
        {10, 20, 40, 8, packRgba(40, 40, 200, 255)},
        {50, 30, 40, 40, packRgba(90, 90, 90, 255)}, // clipped bottom-right
        {12, 22, 8, 4, packRgba(255, 255, 255, 255)},
    };

    // --- reference (CPU) ---
    CtRenderDeviceRef ref(CtRhiSize{W, H});
    CtRhiError refErr = CtRhiError::kOk;
    auto refPipe = ref.createPipeline(CtRhiPipelineDesc{}, refErr);
    EXPECT_EQ(static_cast<int>(ref.beginFrame(nullptr)),
              static_cast<int>(CtRhiError::kOk));
    for (const Fill& f : fills) {
        CtRhiVertex q[6];
        makeQuad(q, f.x, f.y, f.w, f.h, f.rgba);
        ref.uploadVertices(q, 6);
        CtRhiDrawCmd c;
        c.pipeline = refPipe.get();
        c.vertexCount = 6;
        c.scissor = CtRhiRect{0, 0, W, H};
        ref.draw(&c, 1);
    }
    ref.endFrame();

    // --- D3D11 ---
    CtRhiDeviceDesc desc;
    desc.api = CtRhiApi::kD3D11;
    desc.surfaceSize = CtRhiSize{W, H};
    auto dev = crisp::rhi::CtRenderDeviceD3D11::create(desc, err);
    if (!dev)
        return; // probe guarded at the entry point

    CtRhiTextureDesc td;
    td.width = W;
    td.height = H;
    td.renderTarget = true;
    auto target = dev->createTexture(td, err);
    auto pipe = dev->createPipeline(CtRhiPipelineDesc{}, err);
    if (!target || !pipe)
        return;

    EXPECT_EQ(static_cast<int>(dev->beginFrame(target.get())),
              static_cast<int>(CtRhiError::kOk));
    for (const Fill& f : fills) {
        CtRhiVertex q[6];
        makeQuad(q, f.x, f.y, f.w, f.h, f.rgba);
        EXPECT_EQ(static_cast<int>(dev->uploadVertices(q, 6)),
                  static_cast<int>(CtRhiError::kOk));
        CtRhiDrawCmd c;
        c.pipeline = pipe.get();
        c.vertexCount = 6;
        c.scissor = CtRhiRect{0, 0, W, H};
        dev->draw(&c, 1);
    }
    EXPECT_EQ(static_cast<int>(dev->endFrame()),
              static_cast<int>(CtRhiError::kOk));

    CtRhiReadback rb;
    EXPECT_EQ(static_cast<int>(dev->readRenderTarget(rb)),
              static_cast<int>(CtRhiError::kOk));
    const std::uint8_t* gpuPixels = rb.pixels;
    const std::uint8_t* cpuPixels = ref.pixels();
    EXPECT_TRUE(gpuPixels != nullptr);
    EXPECT_TRUE(cpuPixels != nullptr);
    if (!gpuPixels || !cpuPixels)
        return;

    int mismatches = 0;
    int firstX = -1;
    int firstY = -1;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const std::size_t gpuIdx =
                static_cast<std::size_t>(y) * rb.bytesPerRow +
                static_cast<std::size_t>(x) * 4u;
            const std::size_t cpuIdx =
                (static_cast<std::size_t>(y) * static_cast<std::size_t>(W) +
                 static_cast<std::size_t>(x)) * 4u;
            if (std::memcmp(gpuPixels + gpuIdx, cpuPixels + cpuIdx, 4) != 0) {
                if (mismatches == 0) {
                    firstX = x;
                    firstY = y;
                }
                ++mismatches;
            }
        }
    }
    if (mismatches != 0)
        std::printf("first mismatch at (%d,%d), total %d\n", firstX, firstY,
                    mismatches);
    EXPECT_EQ(mismatches, 0);
}

TEST_CASE(rhi_d3d11_persistent_target_keeps_untouched_pixels)
{
    // Sections 5.0 / 4A.3: a damage-only repaint must not clear the rest.
    const int W = 48;
    const int H = 48;
    CtRhiError err = CtRhiError::kOk;
    CtRhiDeviceDesc desc;
    desc.api = CtRhiApi::kD3D11;
    desc.surfaceSize = CtRhiSize{W, H};
    auto dev = crisp::rhi::CtRenderDeviceD3D11::create(desc, err);
    if (!dev)
        return;

    CtRhiTextureDesc td;
    td.width = W;
    td.height = H;
    td.renderTarget = true;
    auto target = dev->createTexture(td, err);
    auto pipe = dev->createPipeline(CtRhiPipelineDesc{}, err);
    if (!target || !pipe)
        return;

    // Frame 1: fill everything.
    dev->beginFrame(target.get());
    CtRhiVertex fillQ[6];
    makeQuad(fillQ, 0, 0, W, H, packRgba(10, 20, 30, 255));
    dev->uploadVertices(fillQ, 6);
    CtRhiDrawCmd c;
    c.pipeline = pipe.get();
    c.vertexCount = 6;
    c.scissor = CtRhiRect{0, 0, W, H};
    dev->draw(&c, 1);
    dev->endFrame();

    // Frame 2: only a 2x2 patch at (20,20), scissored to it.
    dev->beginFrame(target.get());
    CtRhiVertex patchQ[6];
    makeQuad(patchQ, 20, 20, 2, 2, packRgba(200, 0, 0, 255));
    dev->uploadVertices(patchQ, 6);
    CtRhiDrawCmd c2;
    c2.pipeline = pipe.get();
    c2.vertexCount = 6;
    c2.scissor = CtRhiRect{20, 20, 2, 2};
    dev->draw(&c2, 1);
    dev->endFrame();

    CtRhiReadback rb;
    EXPECT_EQ(static_cast<int>(dev->readRenderTarget(rb)),
              static_cast<int>(CtRhiError::kOk));
    if (!rb.pixels)
        return;
    const auto px = [&](int x, int y) {
        const std::size_t idx =
            static_cast<std::size_t>(y) * rb.bytesPerRow +
            static_cast<std::size_t>(x) * 4u;
        return rb.pixels[idx];
    };
    EXPECT_EQ(px(21, 21), 200); // repainted
    EXPECT_EQ(px(2, 2), 10);    // preserved from frame 1 (NOT cleared)
}

TEST_CASE(rhi_d3d11_vertex_capacity_is_enforced)
{
    CtRhiError err = CtRhiError::kOk;
    CtRhiDeviceDesc desc;
    desc.api = CtRhiApi::kD3D11;
    desc.surfaceSize = CtRhiSize{16, 16};
    auto dev = crisp::rhi::CtRenderDeviceD3D11::create(desc, err);
    if (!dev)
        return;
    CtRhiTextureDesc td;
    td.width = 16;
    td.height = 16;
    td.renderTarget = true;
    auto target = dev->createTexture(td, err);
    if (!target)
        return;
    dev->beginFrame(target.get());
    CtRhiVertex one[6]{};
    // Over the per-segment cap must be refused, not silently truncated.
    EXPECT_EQ(static_cast<int>(dev->uploadVertices(one, kMaxVertices + 1)),
              static_cast<int>(CtRhiError::kResourceLimit));
    EXPECT_EQ(static_cast<int>(dev->uploadVertices(nullptr, 6)),
              static_cast<int>(CtRhiError::kResourceLimit));
    dev->endFrame();
}

TEST_CASE(rhi6_d3d11_two_windows_share_vertex_upload)
{
    MultiWindowKit kit;
    makeMultiWindowKit(kit);
    if (!kit.a || !kit.b || !kit.dev || !kit.target || !kit.pipe) {
        std::printf("  SKIP: no D3D11 window/device available\n");
        return;
    }
    CtRhiSurfaceHandle ha{reinterpret_cast<void*>(kit.a)};
    CtRhiSurfaceHandle hb{reinterpret_cast<void*>(kit.b)};
    CtRhiSurfaceId idA = crisp::rhi::kNoSurfaceId;
    CtRhiSurfaceId idB = crisp::rhi::kNoSurfaceId;
    const CtRhiError eA = kit.dev->registerSurface(ha, idA);
    const CtRhiError eB = eA == CtRhiError::kOk
                              ? kit.dev->registerSurface(hb, idB)
                              : eA;
    EXPECT_EQ(static_cast<int>(eA), static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(eB), static_cast<int>(CtRhiError::kOk));
    if (eA != CtRhiError::kOk || eB != CtRhiError::kOk)
        return;
    EXPECT_TRUE(idA != idB);
    EXPECT_EQ(kit.dev->registeredSurfaceCountForTest(), 2u);

    EXPECT_EQ(static_cast<int>(kit.dev->selectSurface(idA)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(kit.dev->activeSurface() == crisp::rhi::kPrimarySurfaceId);
    EXPECT_EQ(static_cast<int>(kit.dev->beginFrame(kit.target.get())),
              static_cast<int>(CtRhiError::kOk));
    CtRhiVertex quad[6];
    makeQuad(quad, 4, 4, 8, 6, packRgba(10, 20, 30, 255));
    EXPECT_EQ(static_cast<int>(kit.dev->uploadVertices(quad, 6)),
              static_cast<int>(CtRhiError::kOk));
    CtRhiDrawCmd cmd;
    cmd.pipeline = kit.pipe.get();
    cmd.vertexCount = 6;
    cmd.scissor = CtRhiRect{0, 0, kit.w, kit.h};
    kit.dev->draw(&cmd, 1);
    EXPECT_EQ(static_cast<int>(kit.dev->endFrame()),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(kit.dev->uploadVerticesCallCountForTest(), 1u);
    std::vector<std::uint8_t> first;
    EXPECT_TRUE(captureRenderTargetBytes(*kit.dev, first));

    EXPECT_EQ(kit.dev->blitColorTargetToBackbuffer(CtRhiRect{0, 0, kit.w, kit.h}),
              CtRhiError::kOk);
    EXPECT_EQ(static_cast<int>(kit.dev->present()), static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(kit.dev->selectSurface(idB)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(kit.dev->uploadVerticesCallCountForTest(), 1u);
    std::vector<std::uint8_t> again;
    EXPECT_TRUE(captureRenderTargetBytes(*kit.dev, again));
    EXPECT_TRUE(first == again);
    EXPECT_EQ(kit.dev->blitColorTargetToBackbuffer(CtRhiRect{0, 0, kit.w, kit.h}),
              CtRhiError::kOk);
    EXPECT_EQ(static_cast<int>(kit.dev->present()), static_cast<int>(CtRhiError::kOk));

    EXPECT_EQ(static_cast<int>(kit.dev->unregisterSurface(idA)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(kit.dev->registeredSurfaceCountForTest(), 1u);
}

TEST_CASE(rhi7_d3d11_matches_reference_for_srgb_target)
{
    // T4: G1-sRGB compares the FINAL ENCODED BYTES, not linear values.
    const int W = 32;
    const int H = 24;
    const Fill fills[] = {
        {0, 0, W, H, packRgba(0, 0, 0, 255)},
        {4, 4, 8, 6, packRgba(64, 100, 128, 255)},
        {12, 8, 6, 4, packRgba(200, 40, 60, 255)},
        {18, 14, 10, 6, packRgba(255, 255, 255, 255)},
    };

    CtRhiTextureDesc td;
    td.width = W;
    td.height = H;
    td.format = CtRhiPixelFormat::kRgba8UnormSrgb;
    td.renderTarget = true;
    CtRhiPipelineDesc pd;
    pd.colorFormat = CtRhiPixelFormat::kRgba8UnormSrgb;

    CtRhiError refErr = CtRhiError::kOk;
    CtRenderDeviceRef ref(CtRhiSize{W, H});
    auto refTarget = ref.createTexture(td, refErr);
    auto refPipe = ref.createPipeline(pd, refErr);
    if (!refTarget || !refPipe)
        return;
    renderFillStream(ref, refTarget.get(), refPipe.get(), fills, 4, W, H);

    CtRhiError err = CtRhiError::kOk;
    CtRhiDeviceDesc desc;
    desc.api = CtRhiApi::kD3D11;
    desc.surfaceSize = CtRhiSize{W, H};
    auto dev = crisp::rhi::CtRenderDeviceD3D11::create(desc, err);
    if (!dev)
        return;
    auto target = dev->createTexture(td, err);
    auto pipe = dev->createPipeline(pd, err);
    if (!target || !pipe)
        return;
    renderFillStream(*dev, target.get(), pipe.get(), fills, 4, W, H);

    CtRhiReadback rb;
    EXPECT_EQ(static_cast<int>(dev->readRenderTarget(rb)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(rb.format),
              static_cast<int>(CtRhiPixelFormat::kRgba8UnormSrgb));
    EXPECT_EQ(static_cast<int>(dev->capturedFormatForTest()),
              static_cast<int>(CtRhiPixelFormat::kRgba8UnormSrgb));
    if (!rb.pixels || !ref.pixels())
        return;
    EXPECT_EQ(countPixelMismatches(rb, ref.pixels(), W, H), 0);

    std::uint8_t px[4] = {};
    readbackPixel(rb, 5, 5, px);
    EXPECT_EQ(px[0], 137);
    EXPECT_EQ(px[1], 168);
    EXPECT_EQ(px[2], 188);
    EXPECT_EQ(px[3], 255);
}

TEST_CASE(rhi7_d3d11_staging_cache_follows_target_format)
{
    // The staging texture is reused, so a format switch MUST invalidate it.
    const int W = 16;
    const int H = 16;
    CtRhiError err = CtRhiError::kOk;
    CtRhiDeviceDesc desc;
    desc.api = CtRhiApi::kD3D11;
    desc.surfaceSize = CtRhiSize{W, H};
    auto dev = crisp::rhi::CtRenderDeviceD3D11::create(desc, err);
    if (!dev)
        return;

    CtRhiTextureDesc td;
    td.width = W;
    td.height = H;
    td.renderTarget = true;
    auto plainTarget = dev->createTexture(td, err);
    td.format = CtRhiPixelFormat::kRgba8UnormSrgb;
    auto srgbTarget = dev->createTexture(td, err);
    CtRhiPipelineDesc pd;
    auto plainPipe = dev->createPipeline(pd, err);
    pd.colorFormat = CtRhiPixelFormat::kRgba8UnormSrgb;
    auto srgbPipe = dev->createPipeline(pd, err);
    if (!plainTarget || !srgbTarget || !plainPipe || !srgbPipe)
        return;

    const Fill fills[] = {{4, 4, 8, 8, packRgba(64, 100, 128, 255)}};
    CtRhiReadback rb;
    std::uint8_t px[4] = {};

    renderFillStream(*dev, plainTarget.get(), plainPipe.get(), fills, 1, W, H);
    EXPECT_EQ(static_cast<int>(dev->readRenderTarget(rb)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(rb.format),
              static_cast<int>(CtRhiPixelFormat::kRgba8Unorm));
    readbackPixel(rb, 5, 5, px);
    EXPECT_EQ(px[0], 64);

    renderFillStream(*dev, srgbTarget.get(), srgbPipe.get(), fills, 1, W, H);
    EXPECT_EQ(static_cast<int>(dev->readRenderTarget(rb)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(rb.format),
              static_cast<int>(CtRhiPixelFormat::kRgba8UnormSrgb));
    readbackPixel(rb, 5, 5, px);
    EXPECT_EQ(px[0], 137);

    renderFillStream(*dev, plainTarget.get(), plainPipe.get(), fills, 1, W, H);
    EXPECT_EQ(static_cast<int>(dev->readRenderTarget(rb)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(rb.format),
              static_cast<int>(CtRhiPixelFormat::kRgba8Unorm));
    readbackPixel(rb, 5, 5, px);
    EXPECT_EQ(px[0], 64);
    EXPECT_EQ(static_cast<int>(dev->capturedFormatForTest()),
              static_cast<int>(CtRhiPixelFormat::kRgba8Unorm));
}

TEST_CASE(rhi7_d3d11_rejects_invalid_rhi7_formats)
{
    CtRhiError err = CtRhiError::kOk;
    CtRhiDeviceDesc desc;
    desc.api = CtRhiApi::kD3D11;
    desc.surfaceSize = CtRhiSize{8, 8};
    auto dev = crisp::rhi::CtRenderDeviceD3D11::create(desc, err);
    if (!dev)
        return;

    CtRhiTextureDesc td;
    td.width = 8;
    td.height = 8;
    td.format = static_cast<CtRhiPixelFormat>(99);
    EXPECT_TRUE(dev->createTexture(td, err) == nullptr);
    EXPECT_EQ(static_cast<int>(err),
              static_cast<int>(CtRhiError::kUnsupportedFormat));

    CtRhiPipelineDesc pd;
    pd.colorFormat = CtRhiPixelFormat::kRgba8UnormSrgb;
    pd.sampleTexture = true; // an sRGB color target is never sampled
    EXPECT_TRUE(dev->createPipeline(pd, err) == nullptr);
    EXPECT_EQ(static_cast<int>(err),
              static_cast<int>(CtRhiError::kUnsupportedFormat));

    pd.sampleTexture = false;
    EXPECT_TRUE(dev->createPipeline(pd, err) != nullptr);
}

#else

TEST_CASE(rhi_d3d11_backend_is_not_built)
{
    // CRISP_RHI_D3D11=OFF: nothing to test here. Kept so the suite is never
    // empty, which would make ctest treat the binary as having no tests.
    EXPECT_TRUE(true);
}

#endif
