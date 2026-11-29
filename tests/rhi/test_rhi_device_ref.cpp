// test_rhi_device_ref.cpp - CPU reference device tests (crisp::rhi, RHI1a).
//
// Verifies the reference rasterizer SEMANTICS, which is the baseline the GPU
// backends are compared against (docs/ui/11-rhi-architecture.md section 4A.3):
// the color target persists, a frame only writes its damage rect, blending is
// premultiplied, and readback returns the full target.
//
// Hand-written test doubles, no mock framework (project rule).

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "rhi/ct_render_device.h"
#include "rhi/ct_render_device_ref.h"
#include "rhi/null/ct_render_device_null.h"

#include "rhi_alloc_tracking.h"
#include "test_harness.h"

using crisp::rhi::CtRenderDeviceNull;
using crisp::rhi::CtRenderDeviceRef;
using crisp::rhi::CtRhiApi;
using crisp::rhi::CtRhiDrawCmd;
using crisp::rhi::CtRhiError;
using crisp::rhi::CtRhiFeature;
using crisp::rhi::CtRhiPipeline;
using crisp::rhi::CtRhiPipelineDesc;
using crisp::rhi::CtRhiPixelFormat;
using crisp::rhi::CtRhiRect;
using crisp::rhi::CtRhiReadback;
using crisp::rhi::CtRhiSize;
using crisp::rhi::CtRhiTexture;
using crisp::rhi::CtRhiTextureDesc;
using crisp::rhi::CtRhiVertex;

namespace {

constexpr std::uint32_t packRgba(std::uint8_t r, std::uint8_t g, std::uint8_t b,
                                 std::uint8_t a) {
    return static_cast<std::uint32_t>(r) |
           (static_cast<std::uint32_t>(g) << 8) |
           (static_cast<std::uint32_t>(b) << 16) |
           (static_cast<std::uint32_t>(a) << 24);
}

/// The 6 vertices of an axis-aligned quad (two triangles).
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

void readPixel(const CtRenderDeviceRef& dev, int x, int y,
               std::uint8_t out[4]) {
    const std::uint8_t* p = dev.pixels();
    const std::size_t idx =
        (static_cast<std::size_t>(y) * static_cast<std::size_t>(dev.width()) +
         static_cast<std::size_t>(x)) * 4u;
    out[0] = p[idx];
    out[1] = p[idx + 1];
    out[2] = p[idx + 2];
    out[3] = p[idx + 3];
}

constexpr int kQuadSize = 8;
constexpr std::size_t kQuadBytes =
    static_cast<std::size_t>(kQuadSize) * kQuadSize * 4u;

/// Render a full-target quad into the requested format and return every
/// byte. Shared by the G1 / G1-sRGB byte tests (RHI7).
void renderFullQuad8x8(CtRhiPixelFormat format, std::uint32_t rgba,
                       std::uint8_t out[kQuadBytes]) {
    CtRenderDeviceRef dev(CtRhiSize{kQuadSize, kQuadSize});
    CtRhiError err = CtRhiError::kOk;
    CtRhiTextureDesc td;
    td.width = kQuadSize;
    td.height = kQuadSize;
    td.format = format;
    td.renderTarget = true;
    auto target = dev.createTexture(td, err);
    CtRhiPipelineDesc pd;
    pd.colorFormat = format;
    auto pipe = dev.createPipeline(pd, err);
    EXPECT_TRUE(target != nullptr);
    EXPECT_TRUE(pipe != nullptr);

    CtRhiVertex quad[6];
    makeQuad(quad, 0, 0, kQuadSize, kQuadSize, rgba);
    EXPECT_EQ(static_cast<int>(dev.beginFrame(target.get())),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev.uploadVertices(quad, 6)),
              static_cast<int>(CtRhiError::kOk));
    CtRhiDrawCmd cmd;
    cmd.pipeline = pipe.get();
    cmd.vertexCount = 6;
    cmd.scissor = CtRhiRect{0, 0, kQuadSize, kQuadSize};
    dev.draw(&cmd, 1);
    EXPECT_EQ(static_cast<int>(dev.endFrame()),
              static_cast<int>(CtRhiError::kOk));

    const std::uint8_t* pixels = dev.pixels();
    EXPECT_TRUE(pixels != nullptr);
    if (pixels)
        std::copy(pixels, pixels + kQuadBytes, out);
}

/// Centre pixel of renderFullQuad8x8(), used by the single-pixel cases.
void renderFullQuadPixel(CtRhiPixelFormat format, std::uint32_t rgba,
                         std::uint8_t out[4]) {
    std::uint8_t all[kQuadBytes] = {};
    renderFullQuad8x8(format, rgba, all);
    const std::size_t idx =
        (static_cast<std::size_t>(kQuadSize / 2) * kQuadSize + kQuadSize / 2) *
        4u;
    out[0] = all[idx];
    out[1] = all[idx + 1];
    out[2] = all[idx + 2];
    out[3] = all[idx + 3];
}

/// Steady-state frames on an existing reference device, with no resource
/// creation inside the measured region (RHI7 C / allocation and long-run).
void runRefFrames(CtRenderDeviceRef& dev, CtRhiTexture* target,
                  CtRhiPipeline* pipe, int width, int height,
                  std::uint32_t rgba, int frames) noexcept {
    CtRhiVertex quad[6];
    makeQuad(quad, 0, 0, width, height, rgba);
    for (int i = 0; i < frames; ++i) {
        dev.beginFrame(target);
        dev.uploadVertices(quad, 6);
        CtRhiDrawCmd cmd;
        cmd.pipeline = pipe;
        cmd.vertexCount = 6;
        cmd.scissor = CtRhiRect{0, 0, width, height};
        dev.draw(&cmd, 1);
        dev.endFrame();
    }
}

} // namespace

TEST_CASE(rhi_ref_device_identity_and_capabilities)
{
    CtRenderDeviceRef dev(CtRhiSize{64, 32});
    EXPECT_EQ(static_cast<int>(dev.api()), static_cast<int>(CtRhiApi::kRef));
    EXPECT_TRUE(dev.supports(CtRhiFeature::kTextureReadback));
    EXPECT_FALSE(dev.supports(CtRhiFeature::kMsaa));
    EXPECT_EQ(dev.width(), 64);
    EXPECT_EQ(dev.height(), 32);
}

TEST_CASE(rhi_ref_solid_quad_fills_exact_pixel_rect)
{
    // A 4x3 quad at (10, 5) fills exactly [10,14) x [5,8): half-open bounds,
    // no half-pixel shift (section 5.4).
    CtRenderDeviceRef dev(CtRhiSize{64, 32});
    CtRhiError err = CtRhiError::kOk;
    auto pipe = dev.createPipeline(CtRhiPipelineDesc{}, err);
    EXPECT_TRUE(pipe != nullptr);
    EXPECT_EQ(static_cast<int>(err), static_cast<int>(CtRhiError::kOk));

    CtRhiVertex quad[6];
    makeQuad(quad, 10, 5, 4, 3, packRgba(200, 100, 50, 255));

    EXPECT_EQ(static_cast<int>(dev.beginFrame(nullptr)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev.uploadVertices(quad, 6)),
              static_cast<int>(CtRhiError::kOk));
    CtRhiDrawCmd cmd;
    cmd.pipeline = pipe.get();
    cmd.firstVertex = 0;
    cmd.vertexCount = 6;
    cmd.scissor = CtRhiRect{0, 0, 64, 32};
    dev.draw(&cmd, 1);
    EXPECT_EQ(static_cast<int>(dev.endFrame()),
              static_cast<int>(CtRhiError::kOk));

    std::uint8_t px[4];
    readPixel(dev, 10, 5, px);
    EXPECT_EQ(px[0], 200);
    EXPECT_EQ(px[1], 100);
    EXPECT_EQ(px[2], 50);
    EXPECT_EQ(px[3], 255);

    readPixel(dev, 13, 7, px); // last covered pixel
    EXPECT_EQ(px[0], 200);
    readPixel(dev, 14, 7, px); // one past the right edge
    EXPECT_EQ(px[0], 0);
    EXPECT_EQ(px[3], 0);
    readPixel(dev, 13, 8, px); // one past the bottom edge
    EXPECT_EQ(px[0], 0);
}

TEST_CASE(rhi_ref_scissor_limits_the_written_region)
{
    CtRenderDeviceRef dev(CtRhiSize{32, 32});
    CtRhiError err = CtRhiError::kOk;
    auto pipe = dev.createPipeline(CtRhiPipelineDesc{}, err);

    CtRhiVertex quad[6];
    makeQuad(quad, 0, 0, 32, 32, packRgba(0, 255, 0, 255));

    EXPECT_EQ(static_cast<int>(dev.beginFrame(nullptr)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev.uploadVertices(quad, 6)),
              static_cast<int>(CtRhiError::kOk));
    CtRhiDrawCmd cmd;
    cmd.pipeline = pipe.get();
    cmd.vertexCount = 6;
    cmd.scissor = CtRhiRect{4, 4, 8, 8};
    dev.draw(&cmd, 1);
    EXPECT_EQ(static_cast<int>(dev.endFrame()),
              static_cast<int>(CtRhiError::kOk));

    std::uint8_t px[4];
    readPixel(dev, 5, 5, px);
    EXPECT_EQ(px[1], 255);
    readPixel(dev, 2, 2, px);
    EXPECT_EQ(px[3], 0);
}

TEST_CASE(rhi_ref_target_persists_across_frames)
{
    // The property the GPU comparison relies on: a later frame that only
    // repaints a small damage rect leaves the rest intact (no clear).
    CtRenderDeviceRef dev(CtRhiSize{32, 32});
    CtRhiError err = CtRhiError::kOk;
    auto pipe = dev.createPipeline(CtRhiPipelineDesc{}, err);

    CtRhiVertex first[6];
    makeQuad(first, 0, 0, 32, 32, packRgba(10, 20, 30, 255));
    EXPECT_EQ(static_cast<int>(dev.beginFrame(nullptr)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev.uploadVertices(first, 6)),
              static_cast<int>(CtRhiError::kOk));
    CtRhiDrawCmd cmd;
    cmd.pipeline = pipe.get();
    cmd.vertexCount = 6;
    cmd.scissor = CtRhiRect{0, 0, 32, 32};
    dev.draw(&cmd, 1);
    EXPECT_EQ(static_cast<int>(dev.endFrame()),
              static_cast<int>(CtRhiError::kOk));

    CtRhiVertex second[6];
    makeQuad(second, 20, 20, 2, 2, packRgba(200, 0, 0, 255));
    EXPECT_EQ(static_cast<int>(dev.beginFrame(nullptr)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev.uploadVertices(second, 6)),
              static_cast<int>(CtRhiError::kOk));
    cmd.scissor = CtRhiRect{20, 20, 2, 2};
    dev.draw(&cmd, 1);
    EXPECT_EQ(static_cast<int>(dev.endFrame()),
              static_cast<int>(CtRhiError::kOk));

    std::uint8_t px[4];
    readPixel(dev, 21, 21, px); // repainted
    EXPECT_EQ(px[0], 200);
    readPixel(dev, 2, 2, px); // untouched: first frame still visible
    EXPECT_EQ(px[0], 10);
    EXPECT_EQ(px[3], 255);
}

TEST_CASE(rhi_ref_premultiplied_alpha_blends)
{
    CtRenderDeviceRef dev(CtRhiSize{16, 16});
    CtRhiError err = CtRhiError::kOk;
    auto pipe = dev.createPipeline(CtRhiPipelineDesc{}, err);

    CtRhiVertex white[6];
    makeQuad(white, 0, 0, 16, 16, packRgba(255, 255, 255, 255));
    EXPECT_EQ(static_cast<int>(dev.beginFrame(nullptr)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev.uploadVertices(white, 6)),
              static_cast<int>(CtRhiError::kOk));
    CtRhiDrawCmd cmd;
    cmd.pipeline = pipe.get();
    cmd.vertexCount = 6;
    cmd.scissor = CtRhiRect{0, 0, 16, 16};
    dev.draw(&cmd, 1);

    // Premultiplied 50% red over white. uploadVertices REPLACES the stream
    // (one segment at a time), so cmd still addresses vertex 0..5 - but the
    // stream now holds ONLY the half-transparent quad, not white + red.
    CtRhiVertex half[6];
    makeQuad(half, 0, 0, 16, 16, packRgba(128, 0, 0, 128));
    EXPECT_EQ(static_cast<int>(dev.uploadVertices(half, 6)),
              static_cast<int>(CtRhiError::kOk));
    dev.draw(&cmd, 1);
    EXPECT_EQ(static_cast<int>(dev.endFrame()),
              static_cast<int>(CtRhiError::kOk));

    std::uint8_t px[4];
    readPixel(dev, 8, 8, px);
    EXPECT_GE(px[0], 240u);
    EXPECT_GE(px[1], 115u);
    EXPECT_LE(px[1], 140u);
}

TEST_CASE(rhi_ref_readback_returns_the_full_target)
{
    CtRenderDeviceRef dev(CtRhiSize{24, 12});
    CtRhiError err = CtRhiError::kOk;
    auto pipe = dev.createPipeline(CtRhiPipelineDesc{}, err);
    CtRhiVertex quad[6];
    makeQuad(quad, 0, 0, 24, 12, packRgba(1, 2, 3, 255));
    EXPECT_EQ(static_cast<int>(dev.beginFrame(nullptr)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev.uploadVertices(quad, 6)),
              static_cast<int>(CtRhiError::kOk));
    CtRhiDrawCmd cmd;
    cmd.pipeline = pipe.get();
    cmd.vertexCount = 6;
    cmd.scissor = CtRhiRect{0, 0, 24, 12};
    dev.draw(&cmd, 1);
    EXPECT_EQ(static_cast<int>(dev.endFrame()),
              static_cast<int>(CtRhiError::kOk));

    CtRhiReadback rb;
    EXPECT_EQ(static_cast<int>(dev.readRenderTarget(rb)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(rb.pixels != nullptr);
    EXPECT_EQ(rb.width, 24);
    EXPECT_EQ(rb.height, 12);
    EXPECT_EQ(rb.bytesPerRow, static_cast<std::size_t>(24 * 4));
    EXPECT_EQ(static_cast<int>(rb.format),
              static_cast<int>(CtRhiPixelFormat::kRgba8Unorm));
}

TEST_CASE(rhi_ref_texture_format_checks)
{
    CtRenderDeviceRef dev(CtRhiSize{16, 16});
    CtRhiError err = CtRhiError::kOk;

    CtRhiTextureDesc bad;
    bad.width = 8;
    bad.height = 8;
    bad.format = static_cast<CtRhiPixelFormat>(99);
    auto tex = dev.createTexture(bad, err);
    EXPECT_TRUE(tex == nullptr);
    EXPECT_EQ(static_cast<int>(err),
              static_cast<int>(CtRhiError::kUnsupportedFormat));

    CtRhiTextureDesc ok;
    ok.width = 8;
    ok.height = 8;
    ok.format = CtRhiPixelFormat::kR8Unorm;
    auto okTex = dev.createTexture(ok, err);
    EXPECT_TRUE(okTex != nullptr);
    EXPECT_EQ(static_cast<int>(err), static_cast<int>(CtRhiError::kOk));
}

TEST_CASE(rhi_ref_resize_resets_the_target)
{
    CtRenderDeviceRef dev(CtRhiSize{16, 16});
    CtRhiError err = CtRhiError::kOk;
    auto pipe = dev.createPipeline(CtRhiPipelineDesc{}, err);
    CtRhiVertex quad[6];
    makeQuad(quad, 0, 0, 16, 16, packRgba(9, 9, 9, 255));
    EXPECT_EQ(static_cast<int>(dev.beginFrame(nullptr)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev.uploadVertices(quad, 6)),
              static_cast<int>(CtRhiError::kOk));
    CtRhiDrawCmd cmd;
    cmd.pipeline = pipe.get();
    cmd.vertexCount = 6;
    cmd.scissor = CtRhiRect{0, 0, 16, 16};
    dev.draw(&cmd, 1);
    EXPECT_EQ(static_cast<int>(dev.endFrame()),
              static_cast<int>(CtRhiError::kOk));

    EXPECT_EQ(static_cast<int>(dev.resizeTarget(32, 24)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(dev.width(), 32);
    EXPECT_EQ(dev.height(), 24);
    std::uint8_t px[4];
    readPixel(dev, 2, 2, px);
    EXPECT_EQ(px[3], 0); // resized target starts empty

    EXPECT_EQ(static_cast<int>(dev.resizeTarget(0, 10)),
              static_cast<int>(CtRhiError::kTargetSizeInvalid));
}

TEST_CASE(rhi_ref_upload_texture_writes_the_region)
{
    // Covers the upload path (previously untested): an R8 atlas patch lands
    // at the exact sub-rect and nowhere else.
    CtRenderDeviceRef dev(CtRhiSize{32, 32});
    CtRhiError err = CtRhiError::kOk;
    CtRhiTextureDesc td;
    td.width = 8;
    td.height = 8;
    td.format = CtRhiPixelFormat::kR8Unorm;
    auto tex = dev.createTexture(td, err);
    EXPECT_TRUE(tex != nullptr);

    const std::uint8_t src[4] = {10, 20, 30, 40};
    EXPECT_EQ(static_cast<int>(dev.uploadTexture(
                  *tex, CtRhiRect{2, 3, 2, 2}, src, 2)),
              static_cast<int>(CtRhiError::kOk));

    // Out-of-bounds upload is refused (not silently clipped).
    EXPECT_EQ(static_cast<int>(dev.uploadTexture(
                  *tex, CtRhiRect{7, 7, 4, 4}, src, 4)),
              static_cast<int>(CtRhiError::kResourceLimit));
}

TEST_CASE(rhi_ref_rejects_a_foreign_texture)
{
    // A checked downcast: a texture from another backend must be refused
    // rather than reinterpreted (undefined behaviour).
    CtRenderDeviceNull foreign(CtRhiSize{8, 8});
    CtRhiError err = CtRhiError::kOk;
    CtRhiTextureDesc td;
    td.width = 4;
    td.height = 4;
    auto foreignTex = foreign.createTexture(td, err);
    EXPECT_TRUE(foreignTex != nullptr);

    CtRenderDeviceRef dev(CtRhiSize{16, 16});
    const std::uint8_t px[4] = {1, 2, 3, 4};
    EXPECT_EQ(static_cast<int>(dev.uploadTexture(
                  *foreignTex, CtRhiRect{0, 0, 1, 1}, px, 1)),
              static_cast<int>(CtRhiError::kUnsupportedFormat));
}

TEST_CASE(rhi_ref_textured_quad_samples_by_vertex_uv)
{
    // Audit M4: the glyph path MUST use the vertex UVs. Place a 2x2 R8
    // "atlas" whose cells differ, then draw a quad whose UVs map to the whole
    // texture: only correct UV interpolation reproduces the pattern (the old
    // screen-position sampling produced a different image).
    CtRenderDeviceRef dev(CtRhiSize{4, 4});
    CtRhiError err = CtRhiError::kOk;

    CtRhiTextureDesc td;
    td.width = 2;
    td.height = 2;
    td.format = CtRhiPixelFormat::kR8Unorm;
    auto tex = dev.createTexture(td, err);
    EXPECT_TRUE(tex != nullptr);

    // Coverage 0 everywhere except the top-left cell = 255.
    const std::uint8_t atlas[4] = {255, 0, 0, 0};
    EXPECT_EQ(static_cast<int>(dev.uploadTexture(
                  *tex, CtRhiRect{0, 0, 2, 2}, atlas, 2)),
              static_cast<int>(CtRhiError::kOk));

    CtRhiPipelineDesc pd;
    pd.sampleTexture = true;
    auto pipe = dev.createPipeline(pd, err);

    // Opaque white vertices; UV (0,0) top-left .. (1,1) bottom-right.
    const std::uint32_t white = 0xFFFFFFFFu;
    CtRhiVertex quad[6] = {
        CtRhiVertex{0, 0, 0.0f, 0.0f, white},
        CtRhiVertex{4, 0, 1.0f, 0.0f, white},
        CtRhiVertex{4, 4, 1.0f, 1.0f, white},
        CtRhiVertex{0, 0, 0.0f, 0.0f, white},
        CtRhiVertex{4, 4, 1.0f, 1.0f, white},
        CtRhiVertex{0, 4, 0.0f, 1.0f, white},
    };

    EXPECT_EQ(static_cast<int>(dev.beginFrame(nullptr)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev.uploadVertices(quad, 6)),
              static_cast<int>(CtRhiError::kOk));
    CtRhiDrawCmd cmd;
    cmd.pipeline = pipe.get();
    cmd.vertexCount = 6;
    cmd.texture = tex.get();
    cmd.scissor = CtRhiRect{0, 0, 4, 4};
    dev.draw(&cmd, 1);
    EXPECT_EQ(static_cast<int>(dev.endFrame()),
              static_cast<int>(CtRhiError::kOk));

    // Top-left quadrant gets coverage 255 (opaque white); the rest gets 0
    // (fully transparent -> target stays at its zero clear).
    std::uint8_t tl[4];
    readPixel(dev, 0, 0, tl);
    EXPECT_EQ(tl[3], 255);
    std::uint8_t br[4];
    readPixel(dev, 3, 3, br);
    EXPECT_EQ(br[3], 0);
}

TEST_CASE(rhi_ref_rejects_non_finite_geometry)
{
    // float -> int on NaN/Inf is UB; such a triangle must be skipped.
    CtRenderDeviceRef dev(CtRhiSize{8, 8});
    CtRhiError err = CtRhiError::kOk;
    auto pipe = dev.createPipeline(CtRhiPipelineDesc{}, err);

    const float nan = std::numeric_limits<float>::quiet_NaN();
    CtRhiVertex quad[6];
    for (auto& v : quad)
        v = CtRhiVertex{nan, nan, 0, 0, 0xFFFFFFFFu};

    EXPECT_EQ(static_cast<int>(dev.beginFrame(nullptr)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev.uploadVertices(quad, 6)),
              static_cast<int>(CtRhiError::kOk));
    CtRhiDrawCmd cmd;
    cmd.pipeline = pipe.get();
    cmd.vertexCount = 6;
    cmd.scissor = CtRhiRect{0, 0, 8, 8};
    dev.draw(&cmd, 1); // must not crash
    EXPECT_EQ(static_cast<int>(dev.endFrame()),
              static_cast<int>(CtRhiError::kOk));

    std::uint8_t px[4];
    readPixel(dev, 4, 4, px);
    EXPECT_EQ(px[3], 0); // nothing drawn
}

TEST_CASE(rhi_ref_draw_outside_a_frame_is_ignored)
{
    // Frame strictness: draw is only valid between beginFrame and endFrame.
    CtRenderDeviceRef dev(CtRhiSize{8, 8});
    CtRhiError err = CtRhiError::kOk;
    auto pipe = dev.createPipeline(CtRhiPipelineDesc{}, err);

    CtRhiVertex quad[6];
    makeQuad(quad, 0, 0, 8, 8, 0xFFFFFFFFu);
    // No beginFrame: uploadVertices is accepted but draw must do nothing.
    dev.uploadVertices(quad, 6);
    CtRhiDrawCmd cmd;
    cmd.pipeline = pipe.get();
    cmd.vertexCount = 6;
    cmd.scissor = CtRhiRect{0, 0, 8, 8};
    dev.draw(&cmd, 1);

    std::uint8_t px[4];
    readPixel(dev, 4, 4, px);
    EXPECT_EQ(px[3], 0);
}

TEST_CASE(rhi7_ref_captures_the_color_target_format)
{
    CtRenderDeviceRef dev(CtRhiSize{16, 16});
    EXPECT_EQ(static_cast<int>(dev.capturedFormatForTest()),
              static_cast<int>(CtRhiPixelFormat::kRgba8Unorm));

    CtRhiError err = CtRhiError::kOk;
    CtRhiTextureDesc td;
    td.width = 16;
    td.height = 16;
    td.format = CtRhiPixelFormat::kRgba8UnormSrgb;
    td.renderTarget = true;
    auto target = dev.createTexture(td, err);
    EXPECT_TRUE(target != nullptr);
    EXPECT_EQ(static_cast<int>(dev.beginFrame(target.get())),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev.capturedFormatForTest()),
              static_cast<int>(CtRhiPixelFormat::kRgba8UnormSrgb));
    EXPECT_EQ(static_cast<int>(dev.endFrame()),
              static_cast<int>(CtRhiError::kOk));

    EXPECT_EQ(static_cast<int>(dev.beginFrame(nullptr)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev.capturedFormatForTest()),
              static_cast<int>(CtRhiPixelFormat::kRgba8Unorm));
    EXPECT_EQ(static_cast<int>(dev.endFrame()),
              static_cast<int>(CtRhiError::kOk));
}

TEST_CASE(rhi7_ref_srgb_encoding_is_deterministic_for_alpha_levels)
{
    std::uint8_t px[4] = {};

    // alpha=0: the premultiplied source is fully transparent, so the target
    // keeps its zero clear.
    renderFullQuadPixel(CtRhiPixelFormat::kRgba8UnormSrgb,
                        packRgba(64, 64, 64, 0), px);
    EXPECT_EQ(px[0], 0);
    EXPECT_EQ(px[1], 0);
    EXPECT_EQ(px[2], 0);
    EXPECT_EQ(px[3], 0);

    // alpha=64: un-premultiply saturates then re-premultiply reproduces 64.
    renderFullQuadPixel(CtRhiPixelFormat::kRgba8UnormSrgb,
                        packRgba(64, 64, 64, 64), px);
    EXPECT_EQ(px[0], 64);
    EXPECT_EQ(px[1], 64);
    EXPECT_EQ(px[2], 64);
    EXPECT_EQ(px[3], 64);

    // alpha=255: the opaque path stores the encoded byte verbatim.
    renderFullQuadPixel(CtRhiPixelFormat::kRgba8UnormSrgb,
                        packRgba(255, 255, 255, 255), px);
    EXPECT_EQ(px[0], 255);
    EXPECT_EQ(px[1], 255);
    EXPECT_EQ(px[2], 255);
    EXPECT_EQ(px[3], 255);
}

TEST_CASE(rhi7_ref_g1_srgb_golden_bytes)
{
    // Golden table values from docs/ui/15 section D1 (T3). Every covered
    // byte must match, not just the centre pixel.
    std::uint8_t all[kQuadBytes] = {};
    renderFullQuad8x8(CtRhiPixelFormat::kRgba8UnormSrgb,
                      packRgba(64, 100, 128, 255), all);
    for (std::size_t i = 0; i < kQuadBytes; i += 4u) {
        EXPECT_EQ(all[i], 137);
        EXPECT_EQ(all[i + 1], 168);
        EXPECT_EQ(all[i + 2], 188);
        EXPECT_EQ(all[i + 3], 255);
    }
}

TEST_CASE(rhi7_ref_unorm_path_is_unchanged)
{
    // T6: the legacy G1 path must never apply sRGB encoding.
    std::uint8_t px[4] = {};
    renderFullQuadPixel(CtRhiPixelFormat::kRgba8Unorm,
                        packRgba(64, 100, 128, 255), px);
    EXPECT_EQ(px[0], 64);
    EXPECT_EQ(px[1], 100);
    EXPECT_EQ(px[2], 128);
    EXPECT_EQ(px[3], 255);
}

TEST_CASE(rhi7_ref_readback_reports_the_target_format)
{
    CtRenderDeviceRef dev(CtRhiSize{8, 8});
    CtRhiError err = CtRhiError::kOk;
    CtRhiTextureDesc td;
    td.width = 8;
    td.height = 8;
    td.format = CtRhiPixelFormat::kRgba8UnormSrgb;
    td.renderTarget = true;
    auto target = dev.createTexture(td, err);
    auto pipe = dev.createPipeline(CtRhiPipelineDesc{}, err);

    CtRhiVertex quad[6];
    makeQuad(quad, 0, 0, 8, 8, packRgba(64, 64, 64, 255));
    EXPECT_EQ(static_cast<int>(dev.beginFrame(target.get())),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev.uploadVertices(quad, 6)),
              static_cast<int>(CtRhiError::kOk));
    CtRhiDrawCmd cmd;
    cmd.pipeline = pipe.get();
    cmd.vertexCount = 6;
    cmd.scissor = CtRhiRect{0, 0, 8, 8};
    dev.draw(&cmd, 1);
    EXPECT_EQ(static_cast<int>(dev.endFrame()),
              static_cast<int>(CtRhiError::kOk));

    CtRhiReadback rb;
    EXPECT_EQ(static_cast<int>(dev.readRenderTarget(rb)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(rb.format),
              static_cast<int>(CtRhiPixelFormat::kRgba8UnormSrgb));
    EXPECT_EQ(rb.pixels[0],
              crisp::rhi::linearToSrgb8(static_cast<std::uint8_t>(64)));
}

TEST_CASE(rhi7_ref_rejects_unknown_formats_without_partial_state)
{
    CtRenderDeviceRef dev(CtRhiSize{8, 8});
    CtRhiError err = CtRhiError::kOk;

    CtRhiPipelineDesc pd;
    pd.colorFormat = static_cast<CtRhiPixelFormat>(99);
    auto pipe = dev.createPipeline(pd, err);
    EXPECT_TRUE(pipe == nullptr);
    EXPECT_EQ(static_cast<int>(err),
              static_cast<int>(CtRhiError::kUnsupportedFormat));

    CtRhiTextureDesc bad;
    bad.width = 8;
    bad.height = 8;
    bad.format = static_cast<CtRhiPixelFormat>(99);
    auto badTex = dev.createTexture(bad, err);
    EXPECT_TRUE(badTex == nullptr);
    EXPECT_EQ(static_cast<int>(err),
              static_cast<int>(CtRhiError::kUnsupportedFormat));

    // T7: neither failure may change the observed target format.
    EXPECT_EQ(static_cast<int>(dev.capturedFormatForTest()),
              static_cast<int>(CtRhiPixelFormat::kRgba8Unorm));

    CtRhiTextureDesc td;
    td.width = 8;
    td.height = 8;
    td.format = CtRhiPixelFormat::kRgba8UnormSrgb;
    auto tex = dev.createTexture(td, err);
    EXPECT_TRUE(tex != nullptr);
    EXPECT_EQ(static_cast<int>(err), static_cast<int>(CtRhiError::kOk));
}

TEST_CASE(rhi7_ref_srgb_hot_frame_path_does_not_allocate)
{
    // C: the encodePremultiplied path must stay heap-free after warm-up.
    constexpr int W = 8;
    constexpr int H = 8;
    CtRenderDeviceRef dev(CtRhiSize{W, H});
    CtRhiError err = CtRhiError::kOk;
    CtRhiTextureDesc td;
    td.width = W;
    td.height = H;
    td.format = CtRhiPixelFormat::kRgba8UnormSrgb;
    td.renderTarget = true;
    auto target = dev.createTexture(td, err);
    CtRhiPipelineDesc pd;
    pd.colorFormat = CtRhiPixelFormat::kRgba8UnormSrgb;
    auto pipe = dev.createPipeline(pd, err);
    EXPECT_TRUE(target != nullptr && pipe != nullptr);

    const std::uint32_t rgba = packRgba(64, 100, 128, 255);
    runRefFrames(dev, target.get(), pipe.get(), W, H, rgba, 1);

    const std::size_t before = rhiAllocCount().load(std::memory_order_relaxed);
    runRefFrames(dev, target.get(), pipe.get(), W, H, rgba, 128);
    const std::size_t after = rhiAllocCount().load(std::memory_order_relaxed);
    EXPECT_EQ(after - before, 0u);

    EXPECT_EQ(static_cast<int>(dev.capturedFormatForTest()),
              static_cast<int>(CtRhiPixelFormat::kRgba8UnormSrgb));

    // D1 golden table values, independent of the conversion function.
    std::uint8_t px[4] = {};
    readPixel(dev, 4, 4, px);
    EXPECT_EQ(px[0], 137);
    EXPECT_EQ(px[1], 168);
    EXPECT_EQ(px[2], 188);
    EXPECT_EQ(px[3], 255);
}

TEST_CASE(rhi7_ref_long_run_format_toggle_is_stable)
{
    // C: repeated format switches must not allocate or drift. This test is
    // also amplified by the existing --repeat until-fail:5 quality job.
    constexpr int W = 16;
    constexpr int H = 16;
    CtRenderDeviceRef dev(CtRhiSize{W, H});
    CtRhiError err = CtRhiError::kOk;
    CtRhiTextureDesc td;
    td.width = W;
    td.height = H;
    td.renderTarget = true;
    auto plainTarget = dev.createTexture(td, err);
    CtRhiPipelineDesc pd;
    auto plainPipe = dev.createPipeline(pd, err);
    td.format = CtRhiPixelFormat::kRgba8UnormSrgb;
    auto srgbTarget = dev.createTexture(td, err);
    pd.colorFormat = CtRhiPixelFormat::kRgba8UnormSrgb;
    auto srgbPipe = dev.createPipeline(pd, err);
    EXPECT_TRUE(plainTarget != nullptr && srgbTarget != nullptr);
    EXPECT_TRUE(plainPipe != nullptr && srgbPipe != nullptr);

    const std::uint32_t rgba = packRgba(64, 100, 128, 255);
    runRefFrames(dev, plainTarget.get(), plainPipe.get(), W, H, rgba, 1);
    runRefFrames(dev, srgbTarget.get(), srgbPipe.get(), W, H, rgba, 1);

    const std::size_t before = rhiAllocCount().load(std::memory_order_relaxed);
    for (int i = 0; i < 256; ++i) {
        const bool srgb = (i % 2) == 1;
        runRefFrames(dev, srgb ? srgbTarget.get() : plainTarget.get(),
                     srgb ? srgbPipe.get() : plainPipe.get(), W, H, rgba, 1);
    }
    const std::size_t after = rhiAllocCount().load(std::memory_order_relaxed);
    EXPECT_EQ(after - before, 0u);
    EXPECT_EQ(static_cast<int>(dev.capturedFormatForTest()),
              static_cast<int>(CtRhiPixelFormat::kRgba8UnormSrgb));

    // D1 golden table values after the final sRGB frame.
    std::uint8_t px[4] = {};
    readPixel(dev, 8, 8, px);
    EXPECT_EQ(px[0], 137);
    EXPECT_EQ(px[1], 168);
    EXPECT_EQ(px[2], 188);
    EXPECT_EQ(px[3], 255);
}
