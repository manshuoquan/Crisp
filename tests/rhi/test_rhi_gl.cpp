// test_rhi_gl.cpp - OpenGL 3.3 core backend tests (crisp::rhi, RHI4).
//
// Covers the RHI4a acceptance cases from
// docs/ui/12-rhi4-opengl-architecture.md section 10.2. The binary is
// probe-guarded by gl_main.cpp: without a >=3.3 core device it returns 77
// (ctest SKIPPED), so CI with GL 1.1 stays green.
//
// G1 headline: GL output == CPU reference, pixel for pixel, on the SAME solid
// command stream as rhi_d3d11_matches_the_reference_for_a_solid_tree.
// Hand-written test doubles only (no mock framework).

#include <cstddef>
#include <memory>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#include "rhi/ct_glyph_rasterizer.h"
#include "rhi/ct_render_device.h"
#include "rhi/ct_render_device_ref.h"
#include "rhi/ct_rhi_paint_backend.h"
#include "rhi/gl/ct_gl_loader.h"
#include "rhi/gl/ct_render_device_gl.h"
#include "rhi/null/ct_render_device_null.h"

#include "ui/ct_paint_backend_pixel.h"
#include "ui/ct_paint_cmd.h"
#include "ui/ct_paint_types.h"
#include "ui/ct_painter.h"

#include "rhi_alloc_tracking.h"
#include "test_harness.h"

using crisp::rhi::CtRhiApi;
using crisp::rhi::CtRhiDeviceDesc;
using crisp::rhi::CtRhiDrawCmd;
using crisp::rhi::CtRhiError;
using crisp::rhi::CtRhiFeature;
using crisp::rhi::CtRhiPixelFormat;
using crisp::rhi::CtRhiPipelineDesc;
using crisp::rhi::CtRhiReadback;
using crisp::rhi::CtRhiRect;
using crisp::rhi::CtRhiSize;
using crisp::rhi::CtRhiSurfaceHandle;
using crisp::rhi::CtRhiTextureDesc;
using crisp::rhi::CtRhiVertex;
using crisp::rhi::CtRenderDeviceGl;
using crisp::rhi::CtRenderDeviceRef;
using crisp::rhi::createRenderDevice;
using crisp::rhi::kMaxVertices;

namespace {

constexpr std::uint32_t packRgba(std::uint8_t r, std::uint8_t g,
                                 std::uint8_t b, std::uint8_t a) noexcept {
    return static_cast<std::uint32_t>(r) |
           (static_cast<std::uint32_t>(g) << 8) |
           (static_cast<std::uint32_t>(b) << 16) |
           (static_cast<std::uint32_t>(a) << 24);
}

void makeQuad(CtRhiVertex out[6], int x, int y, int w, int h,
              std::uint32_t rgba) noexcept {
    const float fx = static_cast<float>(x);
    const float fy = static_cast<float>(y);
    const float fx1 = static_cast<float>(x + w);
    const float fy1 = static_cast<float>(y + h);
    const CtRhiVertex tl{fx, fy, 0, 0, rgba};
    const CtRhiVertex tr{fx1, fy, 0, 0, rgba};
    const CtRhiVertex br{fx1, fy1, 0, 0, rgba};
    const CtRhiVertex bl{fx, fy1, 0, 0, rgba};
    out[0] = tl; out[1] = tr; out[2] = br;
    out[3] = tl; out[4] = br; out[5] = bl;
}

CtRhiDeviceDesc makeDesc(int w, int h, bool debug = false) noexcept {
    CtRhiDeviceDesc d;
    d.api = CtRhiApi::kOpenGL;
    d.surfaceSize = CtRhiSize{w, h};
    d.enableDebugLayer = debug;
    return d;
}

struct Fill {
    int x, y, w, h;
    std::uint32_t rgba;
};

/// The exact solid command stream from the D3D11 reference-match test.
const Fill kSolidFills[] = {
    {0, 0, 64, 48, packRgba(240, 240, 240, 255)},
    {4, 4, 20, 10, packRgba(200, 40, 40, 255)},
    {30, 6, 16, 16, packRgba(40, 200, 40, 255)},
    {10, 20, 40, 8, packRgba(40, 40, 200, 255)},
    {50, 30, 40, 40, packRgba(90, 90, 90, 255)},
    {12, 22, 8, 4, packRgba(255, 255, 255, 255)},
};

/// Draw one fill as a quad on a device inside an active frame.
void drawFill(crisp::rhi::CtRenderDevice& dev,
              crisp::rhi::CtRhiPipeline& pipe, const Fill& f) noexcept {
    CtRhiVertex q[6];
    makeQuad(q, f.x, f.y, f.w, f.h, f.rgba);
    dev.uploadVertices(q, 6);
    CtRhiDrawCmd c;
    c.pipeline = &pipe;
    c.vertexCount = 6;
    c.scissor = CtRhiRect{0, 0, 64, 48};
    dev.draw(&c, 1);
}

/// RHI7/T5: render the same fill stream on any device with assertions.
void drawFillStream(crisp::rhi::CtRenderDevice& dev,
                    crisp::rhi::CtRhiPipeline& pipe, const Fill* fills,
                    std::size_t count, int width, int height) noexcept {
    for (std::size_t i = 0; i < count; ++i) {
        CtRhiVertex q[6];
        makeQuad(q, fills[i].x, fills[i].y, fills[i].w, fills[i].h,
                 fills[i].rgba);
        EXPECT_EQ(static_cast<int>(dev.uploadVertices(q, 6)),
                  static_cast<int>(CtRhiError::kOk));
        CtRhiDrawCmd c;
        c.pipeline = &pipe;
        c.vertexCount = 6;
        c.scissor = CtRhiRect{0, 0, width, height};
        dev.draw(&c, 1);
    }
}

/// Render the solid tree on the CPU reference device; caller owns pixels.
void renderReference(CtRenderDeviceRef& ref) noexcept {
    CtRhiError err = CtRhiError::kOk;
    auto pipe = ref.createPipeline(CtRhiPipelineDesc{}, err);
    ref.beginFrame(nullptr);
    for (const Fill& f : kSolidFills)
        drawFill(ref, *pipe, f);
    ref.endFrame();
}

void drawOneQuad(crisp::rhi::CtRenderDevice& dev,
                 crisp::rhi::CtRhiPipeline& pipe,
                 CtRhiRect scissor, std::uint32_t rgba) noexcept {
    const int w = scissor.width;
    const int h = scissor.height;
    CtRhiVertex q[6];
    makeQuad(q, scissor.x, scissor.y, w, h, rgba);
    dev.uploadVertices(q, 6);
    CtRhiDrawCmd c;
    c.pipeline = &pipe;
    c.vertexCount = 6;
    c.scissor = CtRhiRect{0, 0, 64, 48};
    dev.draw(&c, 1);
}

int countMismatches(const CtRhiReadback& rb, const std::uint8_t* cpu,
                    int w, int h) noexcept {
    int mismatches = 0;
    int firstX = -1, firstY = -1;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::size_t gi =
                static_cast<std::size_t>(y) * rb.bytesPerRow +
                static_cast<std::size_t>(x) * 4u;
            const std::size_t ci =
                (static_cast<std::size_t>(y) * static_cast<std::size_t>(w) +
                 static_cast<std::size_t>(x)) * 4u;
            if (std::memcmp(rb.pixels + gi, cpu + ci, 4) != 0) {
                if (mismatches == 0) { firstX = x; firstY = y; }
                ++mismatches;
            }
        }
    }
    if (mismatches != 0)
        std::printf("first mismatch at (%d,%d), total %d\n",
                    firstX, firstY, mismatches);
    return mismatches;
}

/// Deterministic metrics-only rasterizer for the end-to-end test (solid only).
class StubRasterizer final : public crisp::rhi::CtGlyphRasterizer {
public:
    bool rasterize(const crisp::rhi::CtFontKey&, char16_t,
                   crisp::rhi::CtGlyphBitmap&) override {
        return false; // text is out of scope
    }
    bool metrics(const crisp::rhi::CtFontKey&, std::u16string_view text,
                 crisp::rhi::CtRhiTextMetrics& out) override {
        out.width = static_cast<int>(text.size()) * 8;
        out.height = 16;
        return true;
    }
};

/// A textured quad mapping UV (0,0)..(1,1) onto a rectangle.
void makeTexturedQuad(CtRhiVertex out[6], int x, int y, int w, int h,
                      std::uint32_t rgba) noexcept {
    out[0] = CtRhiVertex{static_cast<float>(x), static_cast<float>(y),
                         0.0f, 0.0f, rgba};
    out[1] = CtRhiVertex{static_cast<float>(x + w), static_cast<float>(y),
                         1.0f, 0.0f, rgba};
    out[2] = CtRhiVertex{static_cast<float>(x + w), static_cast<float>(y + h),
                         1.0f, 1.0f, rgba};
    out[3] = out[0];
    out[4] = out[2];
    out[5] = CtRhiVertex{static_cast<float>(x), static_cast<float>(y + h),
                         0.0f, 1.0f, rgba};
}

/// Read one RGBA pixel from a readback view.
void readPixel(const CtRhiReadback& rb, int x, int y,
               std::uint8_t out[4]) noexcept {
    const std::size_t i = static_cast<std::size_t>(y) * rb.bytesPerRow +
                          static_cast<std::size_t>(x) * 4u;
    for (int c = 0; c < 4; ++c)
        out[c] = rb.pixels[i + static_cast<std::size_t>(c)];
}

/// The 6-command solid tree from test_rhi_pixel_compare / case 3 (doc case 4
/// requires reusing it verbatim, including the clipped and overdraw fills).
const std::vector<Fill> kEndToEndTree = {
    {0, 0, 64, 48, packRgba(240, 240, 240, 255)},
    {4, 4, 20, 10, packRgba(200, 40, 40, 255)},
    {30, 6, 16, 16, packRgba(40, 200, 40, 255)},
    {10, 20, 40, 8, packRgba(40, 40, 200, 255)},
    {50, 30, 40, 40, packRgba(90, 90, 90, 255)}, // clipped bottom-right
    {12, 22, 8, 4, packRgba(255, 255, 255, 255)}, // painter's-order overdraw
};

/// Record the end-to-end solid tree onto a CtPainter (the CPU baseline).
void recordEndToEndBaseline(crisp::ui::CtPainter& painter) noexcept {
    for (const Fill& f : kEndToEndTree)
        painter.fillRect(crisp::ui::CtRect{f.x, f.y, f.w, f.h},
                         crisp::ui::CtColor{
                             static_cast<std::uint8_t>(f.rgba & 0xFFu),
                             static_cast<std::uint8_t>((f.rgba >> 8) & 0xFFu),
                             static_cast<std::uint8_t>((f.rgba >> 16) & 0xFFu),
                             static_cast<std::uint8_t>((f.rgba >> 24) & 0xFFu)});
}

/// Draw a full-screen black background then one textured quad, on a device
/// already inside no frame. Keeps the textured-path cases under 60 lines.
void drawTexturedOverBackground(crisp::rhi::CtRenderDevice& dev,
                                crisp::rhi::CtRhiPipeline& solid,
                                crisp::rhi::CtRhiPipeline& textured,
                                crisp::rhi::CtRhiTexture& texture,
                                crisp::rhi::CtRhiTexture& target,
                                const CtRhiVertex quad[6], int w, int h) noexcept {
    CtRhiVertex bg[6];
    makeQuad(bg, 0, 0, w, h, packRgba(0, 0, 0, 255));
    dev.beginFrame(&target);
    dev.uploadVertices(bg, 6);
    CtRhiDrawCmd bc;
    bc.pipeline = &solid; bc.vertexCount = 6;
    bc.scissor = CtRhiRect{0, 0, w, h};
    dev.draw(&bc, 1);
    dev.uploadVertices(quad, 6);
    CtRhiDrawCmd c;
    c.pipeline = &textured; c.texture = &texture;
    c.vertexCount = 6; c.scissor = CtRhiRect{0, 0, w, h};
    dev.draw(&c, 1);
    dev.endFrame();
}

/// Fill a 4x4 RGBA8 block whose quadrant RED channel encodes a coverage
/// value (255/170/85/0), so the glyph shader's `.r` sampling can be checked.
void fillQuadrantCoverage(std::uint8_t pixels[4 * 4 * 4]) noexcept {
    const std::uint8_t rCov[4] = {255, 170, 85, 0};
    for (int ty = 0; ty < 4; ++ty) {
        for (int tx = 0; tx < 4; ++tx) {
            const std::size_t i = (static_cast<std::size_t>(ty) * 4 + tx) * 4;
            pixels[i] = rCov[(ty / 2) * 2 + (tx / 2)];
            pixels[i + 1] = 0;
            pixels[i + 2] = 0;
            pixels[i + 3] = 255;
        }
    }
}

/// Translate the same tree into CtPaintCmd for the RHI backend.
std::vector<crisp::ui::CtPaintCmd> makeEndToEndCommands() {
    std::vector<crisp::ui::CtPaintCmd> cmds;
    cmds.reserve(kEndToEndTree.size());
    for (const Fill& f : kEndToEndTree) {
        crisp::ui::CtPaintCmd c;
        c.type = crisp::ui::CtPaintCmdType::kFillRect;
        c.rect = crisp::ui::CtRect{f.x, f.y, f.w, f.h};
        c.color = crisp::ui::CtColor{
            static_cast<std::uint8_t>(f.rgba & 0xFFu),
            static_cast<std::uint8_t>((f.rgba >> 8) & 0xFFu),
            static_cast<std::uint8_t>((f.rgba >> 16) & 0xFFu),
            static_cast<std::uint8_t>((f.rgba >> 24) & 0xFFu)};
        cmds.push_back(c);
    }
    return cmds;
}

} // namespace

// --- Case 1: device probe + version parsing + capabilities ----------------
TEST_CASE(rhi_gl_creates_a_device_and_reports_capabilities)
{
    CtRhiError err = CtRhiError::kOk;
    auto dev = CtRenderDeviceGl::create(makeDesc(64, 48), err);
    EXPECT_TRUE(dev != nullptr);
    if (!dev) return;
    EXPECT_EQ(err, CtRhiError::kOk);
    EXPECT_EQ(static_cast<int>(dev->api()), static_cast<int>(CtRhiApi::kOpenGL));
    EXPECT_TRUE(dev->valid());
    EXPECT_TRUE(dev->supports(CtRhiFeature::kNone));
    EXPECT_TRUE(dev->supports(CtRhiFeature::kTextureReadback));
    EXPECT_FALSE(dev->supports(CtRhiFeature::kMsaa));

    // Parse "major.minor" - "4.6.0" must NOT fail a >=3.3 check (case 1).
    const char* v = dev->versionStringForTest();
    int major = 0, minor = 0;
    std::sscanf(v, "%d.%d", &major, &minor);
    EXPECT_TRUE(major > 3 || (major == 3 && minor >= 3));
}

// --- Case 2: factory forwards kOpenGL --------------------------------------
TEST_CASE(rhi_gl_factory_forwards_opengl_requests)
{
    CtRhiError err = CtRhiError::kOk;
    auto dev = createRenderDevice(makeDesc(32, 32), err);
    if (dev) {
        EXPECT_EQ(static_cast<int>(dev->api()),
                  static_cast<int>(CtRhiApi::kOpenGL));
        EXPECT_EQ(err, CtRhiError::kOk);
    } else {
        EXPECT_TRUE(err != CtRhiError::kOk); // defined error, never silent null
    }
}

// --- Case 3: headline - GL vs Ref, pixel identical on the same stream ------
TEST_CASE(rhi_gl_matches_the_reference_for_a_solid_tree)
{
    constexpr int W = 64, H = 48;
    CtRenderDeviceRef ref(CtRhiSize{W, H});
    renderReference(ref);

    CtRhiError err = CtRhiError::kOk;
    auto dev = CtRenderDeviceGl::create(makeDesc(W, H), err);
    if (!dev) return;

    CtRhiTextureDesc td;
    td.width = W; td.height = H; td.renderTarget = true;
    auto target = dev->createTexture(td, err);
    auto pipe = dev->createPipeline(CtRhiPipelineDesc{}, err);
    if (!target || !pipe) return;

    EXPECT_EQ(static_cast<int>(dev->beginFrame(target.get())),
              static_cast<int>(CtRhiError::kOk));
    for (const Fill& f : kSolidFills)
        drawFill(*dev, *pipe, f);
    EXPECT_EQ(static_cast<int>(dev->endFrame()), static_cast<int>(CtRhiError::kOk));

    CtRhiReadback rb;
    EXPECT_EQ(static_cast<int>(dev->readRenderTarget(rb)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(rb.bytesPerRow, static_cast<std::size_t>(W) * 4u);
    EXPECT_EQ(rb.format, CtRhiPixelFormat::kRgba8Unorm);
    if (rb.pixels == nullptr) return;
    EXPECT_EQ(countMismatches(rb, ref.pixels(), W, H), 0);
}

// --- Case 5: vertical orientation (projection sign) ------------------------
TEST_CASE(rhi_gl_keeps_top_row_at_the_top)
{
    constexpr int W = 64, H = 48;
    CtRhiError err = CtRhiError::kOk;
    auto dev = CtRenderDeviceGl::create(makeDesc(W, H), err);
    if (!dev) return;
    CtRhiTextureDesc td;
    td.width = W; td.height = H; td.renderTarget = true;
    auto target = dev->createTexture(td, err);
    auto pipe = dev->createPipeline(CtRhiPipelineDesc{}, err);
    if (!target || !pipe) return;

    EXPECT_EQ(static_cast<int>(dev->beginFrame(target.get())),
              static_cast<int>(CtRhiError::kOk));
    drawOneQuad(*dev, *pipe, CtRhiRect{0, 0, W, 1}, packRgba(255, 0, 0, 255));
    drawOneQuad(*dev, *pipe, CtRhiRect{0, H - 1, W, 1}, packRgba(0, 0, 255, 255));
    dev->endFrame();

    CtRhiReadback rb;
    if (dev->readRenderTarget(rb) != CtRhiError::kOk || rb.pixels == nullptr)
        return;
    const auto pixel = [&rb](int x, int y, int c) {
        return rb.pixels[static_cast<std::size_t>(y) * rb.bytesPerRow +
                         static_cast<std::size_t>(x) * 4u + static_cast<std::size_t>(c)];
    };
    // Row 0 (top) must be red; the last row must be blue (doc D13).
    EXPECT_EQ(pixel(32, 0, 0), 255u);
    EXPECT_EQ(pixel(32, 0, 2), 0u);
    EXPECT_EQ(pixel(32, H - 1, 2), 255u);
    EXPECT_EQ(pixel(32, H - 1, 0), 0u);
}

// --- Case 9: scissor is applied without y conversion -----------------------
TEST_CASE(rhi_gl_scissor_limits_the_draw_region)
{
    constexpr int W = 64, H = 48;
    CtRhiError err = CtRhiError::kOk;
    auto dev = CtRenderDeviceGl::create(makeDesc(W, H), err);
    if (!dev) return;
    CtRhiTextureDesc td;
    td.width = W; td.height = H; td.renderTarget = true;
    auto target = dev->createTexture(td, err);
    auto pipe = dev->createPipeline(CtRhiPipelineDesc{}, err);
    if (!target || !pipe) return;

    EXPECT_EQ(static_cast<int>(dev->beginFrame(target.get())),
              static_cast<int>(CtRhiError::kOk));
    // Background grey over everything.
    CtRhiDrawCmd bg;
    CtRhiVertex q[6];
    makeQuad(q, 0, 0, W, H, packRgba(20, 20, 20, 255));
    dev->uploadVertices(q, 6);
    bg.pipeline = pipe.get(); bg.vertexCount = 6;
    bg.scissor = CtRhiRect{0, 0, W, H};
    dev->draw(&bg, 1);
    // Red quad, but scissor limits it to a small rect.
    makeQuad(q, 0, 0, W, H, packRgba(255, 0, 0, 255));
    dev->uploadVertices(q, 6);
    CtRhiDrawCmd c = bg;
    c.scissor = CtRhiRect{8, 8, 16, 16};
    dev->draw(&c, 1);
    dev->endFrame();

    CtRhiReadback rb;
    if (dev->readRenderTarget(rb) != CtRhiError::kOk || rb.pixels == nullptr)
        return;
    const auto red = [&rb](int x, int y) {
        const std::size_t i = static_cast<std::size_t>(y) * rb.bytesPerRow +
                              static_cast<std::size_t>(x) * 4u;
        return rb.pixels[i] > 200 && rb.pixels[i + 1] < 50;
    };
    EXPECT_TRUE(red(16, 16));   // inside scissor
    EXPECT_FALSE(red(2, 2));    // outside scissor
}

// --- Case 11: frame-state strictness ---------------------------------------
TEST_CASE(rhi_gl_enforces_frame_strictness)
{
    CtRhiError err = CtRhiError::kOk;
    auto dev = CtRenderDeviceGl::create(makeDesc(32, 32), err);
    if (!dev) return;
    CtRhiTextureDesc td;
    td.width = 32; td.height = 32; td.renderTarget = true;
    auto target = dev->createTexture(td, err);
    auto pipe = dev->createPipeline(CtRhiPipelineDesc{}, err);
    if (!target || !pipe) return;

    CtRhiVertex q[6] = {};
    EXPECT_EQ(static_cast<int>(dev->uploadVertices(q, 6)),
              static_cast<int>(CtRhiError::kNotInitialized));
    EXPECT_EQ(static_cast<int>(dev->endFrame()),
              static_cast<int>(CtRhiError::kNotInitialized));

    EXPECT_EQ(static_cast<int>(dev->beginFrame(target.get())),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev->beginFrame(target.get())),
              static_cast<int>(CtRhiError::kResourceLimit));
    dev->endFrame();
}

// --- Case 13: attachSurface semantics --------------------------------------
TEST_CASE(rhi_gl_attach_surface_semantics)
{
    CtRhiError err = CtRhiError::kOk;
    auto dev = CtRenderDeviceGl::create(makeDesc(16, 16), err);
    if (!dev) return;
    CtRhiSurfaceHandle nullHandle;
    nullHandle.native = nullptr;
    EXPECT_EQ(static_cast<int>(dev->attachSurface(nullHandle)),
              static_cast<int>(CtRhiError::kSurfaceNotAttached));

    CtRhiSurfaceHandle fakeHandle;
    fakeHandle.native = reinterpret_cast<void*>(1); // non-null, invalid handle
    // RHI5: a non-null but invalid native handle is refused as
    // kSurfaceNotAttached by platform validation on both WGL and EGL hosts.
    EXPECT_EQ(static_cast<int>(dev->attachSurface(fakeHandle)),
              static_cast<int>(CtRhiError::kSurfaceNotAttached));
    EXPECT_EQ(static_cast<int>(dev->present()), static_cast<int>(CtRhiError::kOk));

    auto platform = crisp::rhi::gl::createGlPlatform();
    if (platform != nullptr && !platform->supportsSurfaces()) {
        EXPECT_EQ(static_cast<int>(dev->selectSurface(1)),
                  static_cast<int>(CtRhiError::kUnsupportedOperation));
        EXPECT_EQ(static_cast<int>(dev->unregisterSurface(1)),
                  static_cast<int>(CtRhiError::kUnsupportedOperation));
        std::uint8_t top[4] = {};
        std::uint8_t bottom[4] = {};
        EXPECT_FALSE(dev->readDefaultFramebufferForTest(top, bottom, 1, 1));
    }
}

// --- Case 14: resource validation ------------------------------------------
TEST_CASE(rhi_gl_validates_resources)
{
    CtRhiError err = CtRhiError::kOk;
    auto dev = CtRenderDeviceGl::create(makeDesc(64, 64), err);
    if (!dev) return;

    CtRhiTextureDesc bad;
    bad.width = 0; bad.height = 8; bad.renderTarget = true;
    EXPECT_EQ(dev->createTexture(bad, err), nullptr);
    EXPECT_EQ(err, CtRhiError::kTargetSizeInvalid);

    CtRhiTextureDesc r8Rt;
    r8Rt.width = 8; r8Rt.height = 8;
    r8Rt.format = CtRhiPixelFormat::kR8Unorm;
    r8Rt.renderTarget = true;
    EXPECT_EQ(dev->createTexture(r8Rt, err), nullptr);
    EXPECT_EQ(err, CtRhiError::kUnsupportedFormat);

    CtRhiPipelineDesc badPipe;
    badPipe.colorFormat = CtRhiPixelFormat::kR8Unorm;
    badPipe.sampleTexture = false;
    EXPECT_EQ(dev->createPipeline(badPipe, err), nullptr);
    EXPECT_EQ(err, CtRhiError::kUnsupportedFormat);

    CtRhiPipelineDesc sampleR8 = badPipe;
    sampleR8.sampleTexture = true;
    EXPECT_TRUE(dev->createPipeline(sampleR8, err) != nullptr);

    // A foreign (Null-device) texture must be rejected by type, not crash.
    crisp::rhi::CtRenderDeviceNull nullDev(CtRhiSize{8, 8});
    CtRhiTextureDesc nd;
    nd.width = 8; nd.height = 8;
    auto foreignTex = nullDev.createTexture(nd, err);
    CtRhiRect region{0, 0, 1, 1};
    std::uint8_t px[4] = {};
    EXPECT_EQ(static_cast<int>(
                  dev->uploadTexture(*foreignTex, region, px, 4)),
              static_cast<int>(CtRhiError::kUnsupportedFormat));
    EXPECT_EQ(static_cast<int>(dev->beginFrame(foreignTex.get())),
              static_cast<int>(CtRhiError::kUnsupportedFormat));
}

// --- Case 12: foreign-thread entries degrade (Release only) ----------------
TEST_CASE(rhi_gl_rejects_a_foreign_thread)
{
#ifndef NDEBUG
    // Debug builds abort on assertSameThread(); this case is Release-only
    // (doc 12 section 10.2 case 12). Mirror the existing rhi_null test.
    return;
#endif
    CtRhiError err = CtRhiError::kOk;
    auto dev = CtRenderDeviceGl::create(makeDesc(16, 16), err);
    if (!dev) return;
    CtRhiError seen = CtRhiError::kOk;
    std::thread worker([&] {
        seen = dev->resizeTarget(8, 8);
    });
    worker.join();
    // NDEBUG builds: assertSameThread() returns false -> kNotInitialized.
    EXPECT_EQ(static_cast<int>(seen), static_cast<int>(CtRhiError::kNotInitialized));
}

// --- Case 17: resizeTarget --------------------------------------------------
TEST_CASE(rhi_gl_resize_target_follows_readback)
{
    CtRhiError err = CtRhiError::kOk;
    auto dev = CtRenderDeviceGl::create(makeDesc(48, 48), err);
    if (!dev) return;
    CtRhiReadback rb;
    EXPECT_EQ(static_cast<int>(dev->readRenderTarget(rb)),
              static_cast<int>(CtRhiError::kReadbackUnsupported));

    CtRhiTextureDesc td;
    td.width = 48; td.height = 48; td.renderTarget = true;
    auto target48 = dev->createTexture(td, err);
    auto pipe = dev->createPipeline(CtRhiPipelineDesc{}, err);
    if (!target48 || !pipe) return;
    dev->beginFrame(target48.get());
    dev->endFrame();

    EXPECT_EQ(static_cast<int>(dev->resizeTarget(64, 64)),
              static_cast<int>(CtRhiError::kOk));
    CtRhiTextureDesc td64 = td;
    td64.width = 64; td64.height = 64;
    auto target64 = dev->createTexture(td64, err);
    if (!target64) return;
    dev->beginFrame(target64.get());
    dev->endFrame();
    EXPECT_EQ(static_cast<int>(dev->readRenderTarget(rb)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(rb.width, 64);
    EXPECT_EQ(rb.height, 64);
}

// --- Case 18: zero heap allocation on the hot frame path -------------------
TEST_CASE(rhi_gl_hot_frame_path_does_not_allocate)
{
    CtRhiError err = CtRhiError::kOk;
    auto dev = CtRenderDeviceGl::create(makeDesc(64, 48), err);
    if (!dev) return;
    CtRhiTextureDesc td;
    td.width = 64; td.height = 48; td.renderTarget = true;
    auto target = dev->createTexture(td, err);
    auto pipe = dev->createPipeline(CtRhiPipelineDesc{}, err);
    if (!target || !pipe) return;

    CtRhiVertex q[6];
    makeQuad(q, 4, 4, 8, 8, packRgba(10, 20, 30, 255));
    CtRhiDrawCmd c;
    c.pipeline = pipe.get(); c.vertexCount = 6;
    c.scissor = CtRhiRect{0, 0, 64, 48};

    // A full frame: 2 upload+draw segments, as specified by case 18.
    const auto runFrame = [&]() {
        dev->beginFrame(target.get());
        dev->uploadVertices(q, 6);
        dev->draw(&c, 1);
        dev->uploadVertices(q, 6); // second segment: orphaning path
        dev->draw(&c, 1);
        dev->endFrame();
    };
    // Warm up: first readRenderTarget lazily allocates the readback buffer.
    runFrame();
    CtRhiReadback rb;
    dev->readRenderTarget(rb);

    const std::size_t before = rhiAllocCount().load(std::memory_order_relaxed);
    runFrame();
    dev->readRenderTarget(rb);
    const std::size_t after = rhiAllocCount().load(std::memory_order_relaxed);
    EXPECT_EQ(after - before, 0u);
}

// --- Case 19: GL error state stays clean -----------------------------------
TEST_CASE(rhi_gl_error_state_stays_clean)
{
    CtRhiError err = CtRhiError::kOk;
    {
        auto dev = CtRenderDeviceGl::create(makeDesc(32, 32), err);
        if (!dev) return;
        CtRhiTextureDesc td;
        td.width = 32; td.height = 32; td.renderTarget = true;
        auto target = dev->createTexture(td, err);
        auto pipe = dev->createPipeline(CtRhiPipelineDesc{}, err);
        if (!target || !pipe) return;
        dev->beginFrame(target.get());
        CtRhiVertex q[6];
        makeQuad(q, 0, 0, 8, 8, packRgba(1, 2, 3, 255));
        dev->uploadVertices(q, 6);
        CtRhiDrawCmd c;
        c.pipeline = pipe.get(); c.vertexCount = 6;
        c.scissor = CtRhiRect{0, 0, 32, 32};
        dev->draw(&c, 1);
        dev->endFrame();
        EXPECT_EQ(dev->lastGlErrorForTest(), 0u);
    }
    // I1: destroy the first device before building a debug-layer one.
    auto debugDev = CtRenderDeviceGl::create(makeDesc(32, 32, true), err);
    EXPECT_TRUE(debugDev != nullptr);
}

// --- Case 20: resource outlives its device -> no-op delete, no crash -------
TEST_CASE(rhi_gl_resource_outliving_device_is_safe)
{
    std::unique_ptr<crisp::rhi::CtRhiTexture> orphan;
    {
        CtRhiError err = CtRhiError::kOk;
        auto dev = CtRenderDeviceGl::create(makeDesc(16, 16), err);
        if (!dev) return;
        CtRhiTextureDesc td;
        td.width = 16; td.height = 16; td.renderTarget = true;
        orphan = dev->createTexture(td, err);
        EXPECT_TRUE(orphan != nullptr);
    } // device destroyed first; token flips false
    orphan.reset(); // must not call glDeleteTextures on a dead context
}

// --- Case 21: resource released on the wrong thread -> skipped -------------
TEST_CASE(rhi_gl_resource_destroyed_off_context_is_safe)
{
    CtRhiError err = CtRhiError::kOk;
    auto dev = CtRenderDeviceGl::create(makeDesc(16, 16), err);
    if (!dev) return;
    CtRhiTextureDesc td;
    td.width = 16; td.height = 16; td.renderTarget = true;
    auto tex = dev->createTexture(td, err);
    if (!tex) return;
    std::thread worker([t = std::move(tex)]() mutable {
        t.reset(); // ctx->isCurrent() is false here -> skip the delete
    });
    worker.join();
}

// --- Case 23: bootstrap failure leaves zero residue (injection) ------------
TEST_CASE(rhi_gl_bootstrap_failure_leaves_no_residue)
{
    // A >GL_MAX_TEXTURE_SIZE surface makes step 9 fail deterministically.
    for (int i = 0; i < 3; ++i) {
        CtRhiError err = CtRhiError::kOk;
        auto dev = CtRenderDeviceGl::create(makeDesc(1 << 20, 1 << 20), err);
        EXPECT_TRUE(dev == nullptr);
        EXPECT_TRUE(err != CtRhiError::kOk);
    }
    EXPECT_EQ(CtRenderDeviceGl::liveDeviceCountForTest(), 0);
    CtRhiError err = CtRhiError::kOk;
    auto good = CtRenderDeviceGl::create(makeDesc(32, 32), err);
    EXPECT_TRUE(good != nullptr); // no leaked platform context blocking later boot
}

// --- Case 24: I1 - a second same-thread device is refused ------------------
TEST_CASE(rhi_gl_same_thread_second_device_is_refused)
{
    CtRhiError err = CtRhiError::kOk;
    auto first = CtRenderDeviceGl::create(makeDesc(32, 32), err);
    if (!first) return;
    CtRhiError secondErr = CtRhiError::kOk;
    auto second = CtRenderDeviceGl::create(makeDesc(32, 32), secondErr);
    EXPECT_TRUE(second == nullptr);
    EXPECT_EQ(static_cast<int>(secondErr), static_cast<int>(CtRhiError::kResourceLimit));
    EXPECT_EQ(CtRenderDeviceGl::liveDeviceCountForTest(), 1);

    // The first device is still fully usable.
    CtRhiTextureDesc td;
    td.width = 32; td.height = 32; td.renderTarget = true;
    auto target = first->createTexture(td, err);
    EXPECT_TRUE(target != nullptr);
}

// --- Case 16: cross-device ownership is rejected, never UB -----------------
TEST_CASE(rhi_gl_rejects_a_foreign_device_texture)
{
    CtRhiError errA = CtRhiError::kOk;
    auto devA = CtRenderDeviceGl::create(makeDesc(32, 32), errA);
    if (!devA) return;
    CtRhiTextureDesc td;
    td.width = 32; td.height = 32; td.renderTarget = true;
    auto texA = devA->createTexture(td, errA);
    auto pipeA = devA->createPipeline(CtRhiPipelineDesc{}, errA);
    if (!texA || !pipeA) return;

    // Invariant I1: a SECOND device must be created on a DIFFERENT thread.
    // On that thread, feed it a texture owned by devA and assert rejection.
    CtRhiError beginResult = CtRhiError::kOk;
    bool secondCreated = false;
    std::thread worker([&] {
        CtRhiError errB = CtRhiError::kOk;
        auto devB = CtRenderDeviceGl::create(makeDesc(32, 32), errB);
        if (!devB)
            return; // second thread could not get a context: skip gracefully
        secondCreated = true;
        auto pipeB = devB->createPipeline(CtRhiPipelineDesc{}, errB);
        // Foreign texture handed to beginFrame -> kResourceLimit (owner != B).
        beginResult = devB->beginFrame(texA.get());
        // Foreign texture in a textured draw must be skipped, not bound.
        CtRhiPipelineDesc tp;
        tp.sampleTexture = true;
        auto texPipe = devB->createPipeline(tp, errB);
        if (texPipe) {
            CtRhiDrawCmd c;
            c.pipeline = texPipe.get();
            c.texture = texA.get();   // foreign context's GL name
            c.vertexCount = 0;        // nothing to draw; skip path only
            c.scissor = CtRhiRect{0, 0, 32, 32};
            devB->beginFrame(nullptr); // still not in a frame; draw is a no-op
            devB->draw(&c, 1);
        }
        (void)pipeB;
    });
    worker.join();
    if (!secondCreated)
        return; // no context on the worker thread: cross-device check skipped
    EXPECT_EQ(static_cast<int>(beginResult),
              static_cast<int>(CtRhiError::kResourceLimit));
}

// ===========================================================================
// RHI4b: texture path, R8 row-pitch zero-copy and end-to-end (doc section 13)
// ===========================================================================

// --- Case 4: end-to-end GL vs PixelBuffer (CtRhiPaintBackend) --------------
TEST_CASE(rhi_gl_matches_pixelbuffer_end_to_end)
{
    const int W = 64, H = 48;
    // Baseline: the CPU paint backend with the same 6-command solid tree.
    crisp::ui::CtPaintBackendPixelBuffer pixel(crisp::ui::CtSize{W, H});
    {
        auto painter = std::make_unique<crisp::ui::CtPainter>();
        EXPECT_TRUE(painter->begin(pixel));
        recordEndToEndBaseline(*painter);
        painter->end();
    }

    CtRhiError err = CtRhiError::kOk;
    auto dev = CtRenderDeviceGl::create(makeDesc(W, H), err);
    if (!dev) return;
    StubRasterizer raster;
    crisp::rhi::CtRhiPaintBackend rhi(*dev, raster, CtRhiSize{W, H});
    EXPECT_EQ(static_cast<int>(rhi.init()), static_cast<int>(CtRhiError::kOk));
    if (!rhi.isReady()) return;

    const std::vector<crisp::ui::CtPaintCmd> cmds = makeEndToEndCommands();
    rhi.submitCommands(cmds.data(), cmds.size());
    crisp::ui::CtRegion damage;
    damage.bounds = crisp::ui::CtRect{0, 0, W, H};
    rhi.flush(damage);
    EXPECT_TRUE(rhi.present(damage.bounds));

    CtRhiReadback rb;
    EXPECT_EQ(static_cast<int>(dev->readRenderTarget(rb)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(rb.pixels != nullptr);
    if (rb.pixels == nullptr) return;
    int mismatches = 0;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const crisp::ui::CtColor want = pixel.pixel(x, y);
            std::uint8_t got[4];
            readPixel(rb, x, y, got);
            if (got[0] != want.r || got[1] != want.g ||
                got[2] != want.b || got[3] != want.a)
                ++mismatches;
        }
    }
    EXPECT_EQ(mismatches, 0);
}

// --- Case 6a: RGBA8 textured quad - four quadrants in place ----------------
TEST_CASE(rhi_gl_textured_quad_maps_rgba8_quadrants)
{
    constexpr int S = 8;
    CtRhiError err = CtRhiError::kOk;
    auto dev = CtRenderDeviceGl::create(makeDesc(S, S), err);
    if (!dev) return;
    // The glyph/textured shader samples coverage from the RED channel
    // (doc E9): outColor = vColor.rgb * texture(atlas, uv).r. To verify UV
    // mapping across four quadrants, store DISTINCT R values per quadrant.
    CtRhiTextureDesc td;
    td.width = 4; td.height = 4; td.format = CtRhiPixelFormat::kRgba8Unorm;
    auto tex = dev->createTexture(td, err);
    if (!tex) return;
    std::uint8_t pixels[4 * 4 * 4] = {};
    fillQuadrantCoverage(pixels);
    EXPECT_EQ(static_cast<int>(dev->uploadTexture(
                  *tex, CtRhiRect{0, 0, 4, 4}, pixels, 16)),
              static_cast<int>(CtRhiError::kOk));

    CtRhiPipelineDesc pd;
    pd.sampleTexture = true;
    auto pipe = dev->createPipeline(pd, err);
    CtRhiTextureDesc rtd;
    rtd.width = S; rtd.height = S; rtd.renderTarget = true;
    auto target = dev->createTexture(rtd, err);
    if (!pipe || !target) return;
    CtRhiPipelineDesc sd;
    auto solidPipe = dev->createPipeline(sd, err);
    if (!solidPipe) return;
    CtRhiVertex quad[6];
    makeTexturedQuad(quad, 0, 0, S, S, packRgba(255, 255, 255, 255));
    drawTexturedOverBackground(*dev, *solidPipe, *pipe, *tex, *target,
                               quad, S, S);

    CtRhiReadback rb;
    EXPECT_EQ(static_cast<int>(dev->readRenderTarget(rb)),
              static_cast<int>(CtRhiError::kOk));
    if (rb.pixels == nullptr) return;
    // Projection flips y: readback row 0 == UI y=0 == texture row 0.
    std::uint8_t p[4];
    readPixel(rb, 1, 1, p);
    EXPECT_TRUE(p[0] >= 250u);              // top-left: cov 255
    readPixel(rb, 6, 1, p);
    EXPECT_TRUE(p[0] >= 165u && p[0] <= 175u); // top-right: cov 170
    readPixel(rb, 1, 6, p);
    EXPECT_TRUE(p[0] >= 80u && p[0] <= 90u);   // bottom-left: cov 85
    readPixel(rb, 6, 6, p);
    EXPECT_TRUE(p[0] <= 5u);               // bottom-right: cov 0 -> black
}

// --- Case 6b: R8 textured quad matches the CPU reference -------------------
TEST_CASE(rhi_gl_textured_quad_matches_reference)
{
    constexpr int S = 4;
    CtRenderDeviceRef ref(CtRhiSize{S, S});
    CtRhiError err = CtRhiError::kOk;
    // Uniform coverage (all 255): NEAREST sampling at quad-edge texels can
    // differ by one texel between the GPU and the CPU reference's int()
    // truncation; a uniform atlas removes that ambiguity so this case tests
    // the TEXTURED DRAW PATH (sampling + blend + blend-mode) deterministically.
    // Quadrant/UV placement is covered separately by
    // rhi_gl_textured_quad_maps_rgba8_quadrants (case 6a).
    constexpr int A = 4;
    std::uint8_t atlas[A * A] = {};
    std::memset(atlas, 255, sizeof(atlas));
    auto refTex = ref.createTexture(
        CtRhiTextureDesc{A, A, CtRhiPixelFormat::kR8Unorm, false}, err);
    ref.uploadTexture(*refTex, CtRhiRect{0, 0, A, A}, atlas, A);
    CtRhiPipelineDesc pd;
    pd.sampleTexture = true;
    auto refPipe = ref.createPipeline(pd, err);
    CtRhiVertex quad[6];
    makeTexturedQuad(quad, 0, 0, S, S, packRgba(255, 255, 255, 255));
    ref.beginFrame(nullptr);
    ref.uploadVertices(quad, 6);
    CtRhiDrawCmd rc;
    rc.pipeline = refPipe.get(); rc.texture = refTex.get();
    rc.vertexCount = 6; rc.scissor = CtRhiRect{0, 0, S, S};
    ref.draw(&rc, 1);
    ref.endFrame();

    auto dev = CtRenderDeviceGl::create(makeDesc(S, S), err);
    if (!dev) return;
    auto glTex = dev->createTexture(
        CtRhiTextureDesc{A, A, CtRhiPixelFormat::kR8Unorm, false}, err);
    dev->uploadTexture(*glTex, CtRhiRect{0, 0, A, A}, atlas, A);
    auto glPipe = dev->createPipeline(pd, err);
    CtRhiTextureDesc rtd;
    rtd.width = S; rtd.height = S; rtd.renderTarget = true;
    auto target = dev->createTexture(rtd, err);
    if (!glTex || !glPipe || !target) return;
    dev->beginFrame(target.get());
    dev->uploadVertices(quad, 6);
    CtRhiDrawCmd gc = rc;
    gc.pipeline = glPipe.get(); gc.texture = glTex.get();
    dev->draw(&gc, 1);
    dev->endFrame();

    CtRhiReadback rb;
    EXPECT_EQ(static_cast<int>(dev->readRenderTarget(rb)),
              static_cast<int>(CtRhiError::kOk));
    if (rb.pixels == nullptr) return;
    EXPECT_EQ(countMismatches(rb, ref.pixels(), S, S), 0);
}

// --- Case 7: R8 row-pitch upload with zero allocation (E10) ----------------
TEST_CASE(rhi_gl_r8_row_pitch_upload_is_zero_copy)
{
    constexpr int W = 64, H = 64;
    CtRhiError err = CtRhiError::kOk;
    auto dev = CtRenderDeviceGl::create(makeDesc(W, H), err);
    if (!dev) return;
    // A 64x64 R8 atlas, prefilled with a known pattern (0x40).
    CtRhiTextureDesc td;
    td.width = W; td.height = H; td.format = CtRhiPixelFormat::kR8Unorm;
    auto tex = dev->createTexture(td, err);
    if (!tex) return;
    std::uint8_t prefill[W * H];
    std::memset(prefill, 0x40, sizeof(prefill));
    EXPECT_EQ(static_cast<int>(dev->uploadTexture(
                  *tex, CtRhiRect{0, 0, W, H}, prefill, W)),
              static_cast<int>(CtRhiError::kOk));

    // Patch cols 0..7 with 0xFF, bytesPerRow = 64 (the atlas stride). The
    // staging buffer must be a FULL stride x height block: GL reads rows at
    // bytesPerRow offsets, so an 8*H buffer would be read out of bounds.
    std::uint8_t patch[W * H];
    for (int row = 0; row < H; ++row) {
        std::memset(patch + row * W, 0xFF, 8);       // patched columns
        std::memset(patch + row * W + 8, 0x40, W - 8); // rest: prefill
    }
    const std::size_t before = rhiAllocCount().load(std::memory_order_relaxed);
    EXPECT_EQ(static_cast<int>(dev->uploadTexture(
                  *tex, CtRhiRect{0, 0, 8, H}, patch, W)),
              static_cast<int>(CtRhiError::kOk));
    const std::size_t after = rhiAllocCount().load(std::memory_order_relaxed);
    EXPECT_EQ(after - before, 0u); // E10: no repack allocation

    // Sample the atlas across a full-screen quad: coverage 0xFF -> white,
    // 0x40 -> grey. Verify column 8 kept the prefill value.
    CtRhiPipelineDesc pd;
    pd.sampleTexture = true;
    auto pipe = dev->createPipeline(pd, err);
    CtRhiTextureDesc rtd;
    rtd.width = W; rtd.height = H; rtd.renderTarget = true;
    auto target = dev->createTexture(rtd, err);
    if (!pipe || !target) return;
    CtRhiPipelineDesc sd;
    auto solidPipe = dev->createPipeline(sd, err);
    if (!solidPipe) return;
    CtRhiVertex quad[6];
    makeTexturedQuad(quad, 0, 0, W, H, packRgba(255, 255, 255, 255));
    drawTexturedOverBackground(*dev, *solidPipe, *pipe, *tex, *target,
                               quad, W, H);
    CtRhiReadback rb;
    EXPECT_EQ(static_cast<int>(dev->readRenderTarget(rb)),
              static_cast<int>(CtRhiError::kOk));
    if (rb.pixels == nullptr) return;
    std::uint8_t p[4];
    readPixel(rb, 4, 32, p);  // patched column
    EXPECT_GE(p[0], 250u);
    readPixel(rb, 12, 32, p); // preserved column 8..63 (0x40 -> ~64)
    EXPECT_TRUE(p[0] >= 60u && p[0] <= 68u);
}

// --- Case 8: persistent target keeps pixels outside the damage -------------
TEST_CASE(rhi_gl_persistent_target_keeps_untouched_pixels)
{
    constexpr int W = 48, H = 48;
    CtRhiError err = CtRhiError::kOk;
    auto dev = CtRenderDeviceGl::create(makeDesc(W, H), err);
    if (!dev) return;
    CtRhiTextureDesc td;
    td.width = W; td.height = H; td.renderTarget = true;
    auto target = dev->createTexture(td, err);
    auto pipe = dev->createPipeline(CtRhiPipelineDesc{}, err);
    if (!target || !pipe) return;

    // Full frame: solid grey.
    CtRhiVertex q[6];
    makeQuad(q, 0, 0, W, H, packRgba(10, 20, 30, 255));
    auto drawFrame = [&](CtRhiRect scissor) {
        dev->beginFrame(target.get());
        dev->uploadVertices(q, 6);
        CtRhiDrawCmd c;
        c.pipeline = pipe.get(); c.vertexCount = 6; c.scissor = scissor;
        dev->draw(&c, 1);
        dev->endFrame();
    };
    drawFrame(CtRhiRect{0, 0, W, H});
    CtRhiReadback before;
    dev->readRenderTarget(before);
    std::uint8_t farBefore[4];
    readPixel(before, 40, 40, farBefore);

    // Small damage patch drawn with a new color, small scissor.
    makeQuad(q, 4, 4, 8, 8, packRgba(200, 0, 0, 255));
    drawFrame(CtRhiRect{4, 4, 8, 8});
    CtRhiReadback after;
    dev->readRenderTarget(after);
    std::uint8_t farAfter[4];
    readPixel(after, 40, 40, farAfter);
    for (int c = 0; c < 4; ++c)
        EXPECT_EQ(farAfter[c], farBefore[c]); // outside damage unchanged
    std::uint8_t inside[4];
    readPixel(after, 6, 6, inside);
    EXPECT_EQ(inside[0], 200u); // damage patched
}

// --- Case 10: readback contract --------------------------------------------
TEST_CASE(rhi_gl_readback_contract)
{
    constexpr int W = 32, H = 24;
    CtRhiError err = CtRhiError::kOk;
    auto dev = CtRenderDeviceGl::create(makeDesc(W, H), err);
    if (!dev) return;
    CtRhiTextureDesc td;
    td.width = W; td.height = H; td.renderTarget = true;
    auto target = dev->createTexture(td, err);
    auto pipe = dev->createPipeline(CtRhiPipelineDesc{}, err);
    if (!target || !pipe) return;
    CtRhiVertex q[6];
    makeQuad(q, 0, 0, W, H, packRgba(7, 8, 9, 255));
    dev->beginFrame(target.get());
    dev->uploadVertices(q, 6);
    CtRhiDrawCmd c;
    c.pipeline = pipe.get(); c.vertexCount = 6;
    c.scissor = CtRhiRect{0, 0, W, H};
    dev->draw(&c, 1);
    dev->endFrame();

    CtRhiReadback rb;
    EXPECT_EQ(static_cast<int>(dev->readRenderTarget(rb)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(rb.bytesPerRow, static_cast<std::size_t>(W) * 4u);
    EXPECT_EQ(rb.format, CtRhiPixelFormat::kRgba8Unorm);
    const std::uint8_t* firstBuffer = rb.pixels;
    std::uint8_t p0[4];
    readPixel(rb, 1, 1, p0);
    // A second readback returns the same device-owned buffer.
    CtRhiReadback rb2;
    dev->readRenderTarget(rb2);
    EXPECT_EQ(rb2.pixels, firstBuffer);
    // Starting another frame does not invalidate the buffer contents yet.
    dev->beginFrame(target.get());
    std::uint8_t p1[4];
    readPixel(rb, 1, 1, p1);
    for (int c = 0; c < 4; ++c)
        EXPECT_EQ(p1[c], p0[c]);
}

// --- Case 15: uploadTexture row-pitch validation (E14) ---------------------
TEST_CASE(rhi_gl_upload_texture_row_pitch_validation)
{
    CtRhiError err = CtRhiError::kOk;
    auto dev = CtRenderDeviceGl::create(makeDesc(16, 16), err);
    if (!dev) return;
    CtRhiTextureDesc td;
    td.width = 8; td.height = 8; td.format = CtRhiPixelFormat::kRgba8Unorm;
    auto tex = dev->createTexture(td, err);
    if (!tex) return;
    std::uint8_t px[8 * 8 * 4] = {};
    CtRhiRect region{0, 0, 4, 4};

    // bpr % bpp != 0 -> kUnsupportedFormat (17 is not divisible by 4).
    EXPECT_EQ(static_cast<int>(dev->uploadTexture(
                  *tex, region, px, 17)),
              static_cast<int>(CtRhiError::kUnsupportedFormat));
    // bpr/bpp < region.width -> kResourceLimit (8/4=2 < 4).
    EXPECT_EQ(static_cast<int>(dev->uploadTexture(
                  *tex, region, px, 8)),
              static_cast<int>(CtRhiError::kResourceLimit));
    // Region out of bounds -> kResourceLimit.
    CtRhiRect oob{6, 6, 4, 4}; // 6+4 > 8
    EXPECT_EQ(static_cast<int>(dev->uploadTexture(
                  *tex, oob, px, 32)),
              static_cast<int>(CtRhiError::kResourceLimit));
}

// --- Case 22: cross-backend GL vs D3D11 (skipped when D3D11 unavailable) ----
TEST_CASE(rhi_gl_matches_d3d11_when_both_available)
{
    // rhi_gl_tests does not link the D3D11 backend directly; use the factory.
    // If D3D11 cannot be created, the assertion is skipped (doc case 22).
    constexpr int W = 32, H = 32;
    CtRhiError err = CtRhiError::kOk;
    CtRhiDeviceDesc d3dDesc;
    d3dDesc.api = CtRhiApi::kD3D11;
    d3dDesc.surfaceSize = CtRhiSize{W, H};
    auto d3d = createRenderDevice(d3dDesc, err);
    if (!d3d) return; // no D3D11 available: optional case skipped

    CtRhiTextureDesc td;
    td.width = W; td.height = H; td.renderTarget = true;
    auto d3dTarget = d3d->createTexture(td, err);
    auto d3dPipe = d3d->createPipeline(CtRhiPipelineDesc{}, err);
    if (!d3dTarget || !d3dPipe) return;
    CtRhiVertex quad[6];
    CtRhiVertex bg[6];
    makeQuad(bg, 0, 0, W, H, packRgba(0, 0, 0, 255));
    makeQuad(quad, 4, 4, 12, 8, packRgba(200, 100, 50, 255));
    d3d->beginFrame(d3dTarget.get());
    d3d->uploadVertices(bg, 6);
    CtRhiDrawCmd c;
    c.pipeline = d3dPipe.get(); c.vertexCount = 6;
    c.scissor = CtRhiRect{0, 0, W, H};
    d3d->draw(&c, 1);
    d3d->uploadVertices(quad, 6);
    d3d->draw(&c, 1);
    d3d->endFrame();
    CtRhiReadback d3dRb;
    if (d3d->readRenderTarget(d3dRb) != CtRhiError::kOk) return;

    auto gl = CtRenderDeviceGl::create(makeDesc(W, H), err);
    if (!gl) return;
    auto glTarget = gl->createTexture(td, err);
    auto glPipe = gl->createPipeline(CtRhiPipelineDesc{}, err);
    if (!glTarget || !glPipe) return;
    gl->beginFrame(glTarget.get());
    gl->uploadVertices(bg, 6);
    c.pipeline = glPipe.get();
    gl->draw(&c, 1);
    gl->uploadVertices(quad, 6);
    gl->draw(&c, 1);
    gl->endFrame();
    CtRhiReadback glRb;
    if (gl->readRenderTarget(glRb) != CtRhiError::kOk) return;
    // Both backends render into an initially-zero target with one quad.
    int mismatches = 0;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const std::size_t i = static_cast<std::size_t>(y) *
                                      glRb.bytesPerRow +
                                  static_cast<std::size_t>(x) * 4u;
            if (std::memcmp(glRb.pixels + i, d3dRb.pixels + i, 4) != 0)
                ++mismatches;
        }
    }
    EXPECT_EQ(mismatches, 0);
}

// --- RHI7/T5: GL sRGB target == CPU reference, byte for byte ---------------
TEST_CASE(rhi7_gl_matches_reference_for_srgb_target)
{
    constexpr int W = 64, H = 48;
    const Fill fills[] = {
        {0, 0, W, H, packRgba(0, 0, 0, 255)},
        {4, 4, 8, 6, packRgba(64, 100, 128, 255)},
        {12, 8, 6, 4, packRgba(200, 40, 60, 255)},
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
    EXPECT_EQ(static_cast<int>(ref.beginFrame(refTarget.get())),
              static_cast<int>(CtRhiError::kOk));
    drawFillStream(ref, *refPipe, fills, 3, W, H);
    EXPECT_EQ(static_cast<int>(ref.endFrame()),
              static_cast<int>(CtRhiError::kOk));

    CtRhiError err = CtRhiError::kOk;
    auto dev = CtRenderDeviceGl::create(makeDesc(W, H), err);
    if (!dev)
        return;
    auto target = dev->createTexture(td, err);
    auto pipe = dev->createPipeline(pd, err);
    if (!target || !pipe)
        return;
    EXPECT_EQ(static_cast<int>(dev->beginFrame(target.get())),
              static_cast<int>(CtRhiError::kOk));
    drawFillStream(*dev, *pipe, fills, 3, W, H);
    EXPECT_EQ(static_cast<int>(dev->endFrame()),
              static_cast<int>(CtRhiError::kOk));

    CtRhiReadback rb;
    EXPECT_EQ(static_cast<int>(dev->readRenderTarget(rb)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(rb.format),
              static_cast<int>(CtRhiPixelFormat::kRgba8UnormSrgb));
    EXPECT_EQ(static_cast<int>(dev->capturedFormatForTest()),
              static_cast<int>(CtRhiPixelFormat::kRgba8UnormSrgb));
    if (!rb.pixels || !ref.pixels())
        return;
    EXPECT_EQ(countMismatches(rb, ref.pixels(), W, H), 0);

    // (5,5) lies inside the second fill: its premultiplied linear colour is
    // (64,100,128,255), so derive the golden bytes from the D1 conversion.
    const std::size_t idx = 5u * rb.bytesPerRow + 5u * 4u;
    EXPECT_EQ(rb.pixels[idx], crisp::rhi::linearToSrgb8(64));
    EXPECT_EQ(rb.pixels[idx + 1], crisp::rhi::linearToSrgb8(100));
    EXPECT_EQ(rb.pixels[idx + 2], crisp::rhi::linearToSrgb8(128));
    EXPECT_EQ(rb.pixels[idx + 3], 255);
}

TEST_CASE(rhi7_gl_rejects_invalid_rhi7_formats)
{
    CtRhiError err = CtRhiError::kOk;
    auto dev = CtRenderDeviceGl::create(makeDesc(8, 8), err);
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
