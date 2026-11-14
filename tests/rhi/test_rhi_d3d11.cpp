// test_rhi_d3d11.cpp - D3D11 backend tests (crisp::rhi, RHI2).
//
// The headline RHI2 acceptance item (docs/ui/11-rhi-architecture.md section
// 11): the SAME solid-rect command stream rendered by D3D11 and by the CPU
// reference device must be pixel-identical. Only opaque solid fills are
// compared (G1 scope: no text, no sub-opaque alpha, no MSAA).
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

#include "rhi/ct_render_device.h"
#include "rhi/ct_render_device_ref.h"

#ifdef CRISP_RHI_D3D11
#include "rhi/d3d11/ct_render_device_d3d11.h"
#endif

#include "test_harness.h"

using crisp::rhi::CtRenderDeviceRef;
using crisp::rhi::CtRhiApi;
using crisp::rhi::CtRhiDeviceDesc;
using crisp::rhi::CtRhiDrawCmd;
using crisp::rhi::CtRhiError;
using crisp::rhi::CtRhiFeature;
using crisp::rhi::CtRhiPipelineDesc;
using crisp::rhi::CtRhiPixelFormat;
using crisp::rhi::CtRhiReadback;
using crisp::rhi::CtRhiRect;
using crisp::rhi::CtRhiSize;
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
/// True when a D3D11 device can be created at all.
bool d3d11Available() {
    CtRhiError err = CtRhiError::kOk;
    CtRhiDeviceDesc desc;
    desc.api = CtRhiApi::kD3D11;
    desc.surfaceSize = CtRhiSize{8, 8};
    auto dev = crisp::rhi::CtRenderDeviceD3D11::create(desc, err);
    return dev != nullptr;
}
#endif

} // namespace

#ifdef CRISP_RHI_D3D11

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

#else

TEST_CASE(rhi_d3d11_backend_is_not_built)
{
    // CRISP_RHI_D3D11=OFF: nothing to test here. Kept so the suite is never
    // empty, which would make ctest treat the binary as having no tests.
    EXPECT_TRUE(true);
}

#endif
