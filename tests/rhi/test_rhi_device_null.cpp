// test_rhi_device_null.cpp - headless capture device tests (crisp::rhi,
// RHI1a).
//
// The Null device is the reason translation bugs fail in RHI1a instead of
// RHI2: it captures the vertex stream so coordinates, premultiplied colours
// and UVs can be asserted WITHOUT a GPU
// (docs/ui/11-rhi-architecture.md section 4A.2 / section 8).
//
// Hand-written test doubles, no mock framework (project rule).

#include <cstddef>
#include <cstdint>
#include <thread>

#include "rhi/ct_render_device.h"
#include "rhi/null/ct_render_device_null.h"

#include "rhi_alloc_tracking.h"
#include "test_harness.h"

using crisp::rhi::CtRenderDeviceNull;
using crisp::rhi::CtRhiApi;
using crisp::rhi::CtRhiDeviceDesc;
using crisp::rhi::CtRhiDrawCmd;
using crisp::rhi::CtRhiError;
using crisp::rhi::CtRhiFeature;
using crisp::rhi::CtRhiPipeline;
using crisp::rhi::CtRhiPipelineDesc;
using crisp::rhi::CtRhiPixelFormat;
using crisp::rhi::CtRhiRect;
using crisp::rhi::CtRhiSize;
using crisp::rhi::CtRhiSurfaceHandle;
using crisp::rhi::CtRhiSurfaceId;
using crisp::rhi::CtRhiTexture;
using crisp::rhi::CtRhiTextureDesc;
using crisp::rhi::CtRhiVertex;
using crisp::rhi::createRenderDevice;

namespace {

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

/// One steady-state frame on the Null device (no resource creation).
void runNullFrames(CtRenderDeviceNull& dev, CtRhiTexture* target,
                   CtRhiPipeline* pipe, int frames) noexcept {
    CtRhiVertex quad[6];
    makeQuad(quad, 0, 0, 32, 24, 0xFFFFFFFFu);
    for (int i = 0; i < frames; ++i) {
        dev.beginFrame(target);
        dev.uploadVertices(quad, 6);
        CtRhiDrawCmd cmd;
        cmd.pipeline = pipe;
        cmd.vertexCount = 6;
        cmd.scissor = CtRhiRect{0, 0, 32, 24};
        dev.draw(&cmd, 1);
        dev.endFrame();
    }
}

} // namespace

TEST_CASE(rhi_null_captures_the_vertex_stream)
{
    CtRenderDeviceNull dev(CtRhiSize{64, 64});
    CtRhiError err = CtRhiError::kOk;
    auto pipe = dev.createPipeline(CtRhiPipelineDesc{}, err);
    EXPECT_TRUE(pipe != nullptr);

    CtRhiVertex quad[6];
    makeQuad(quad, 10, 5, 4, 3, 0xFF0000FFu); // R=255, A=255

    EXPECT_EQ(static_cast<int>(dev.beginFrame(nullptr)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev.uploadVertices(quad, 6)),
              static_cast<int>(CtRhiError::kOk));

    CtRhiDrawCmd cmd;
    cmd.pipeline = pipe.get();
    cmd.vertexCount = 6;
    cmd.scissor = CtRhiRect{0, 0, 64, 64};
    dev.draw(&cmd, 1);
    EXPECT_EQ(static_cast<int>(dev.endFrame()),
              static_cast<int>(CtRhiError::kOk));

    std::uint32_t n = 0;
    const CtRhiVertex* verts = dev.capturedVertices(n);
    EXPECT_EQ(n, 6u);
    EXPECT_TRUE(verts != nullptr);
    // Geometry assertion: the corners are exactly the requested pixels.
    EXPECT_EQ(verts[0].x, 10.0f);
    EXPECT_EQ(verts[0].y, 5.0f);
    EXPECT_EQ(verts[1].x, 14.0f); // x + w
    EXPECT_EQ(verts[2].y, 8.0f);  // y + h
    // Colour is captured verbatim (the translation layer premultiplies).
    EXPECT_EQ(verts[0].rgba, 0xFF0000FFu);
    // Solid path: UVs stay zero.
    EXPECT_EQ(verts[0].u, 0.0f);
    EXPECT_EQ(verts[0].v, 0.0f);

    std::size_t nd = 0;
    const CtRhiDrawCmd* draws = dev.capturedDraws(nd);
    EXPECT_EQ(nd, 1u);
    EXPECT_TRUE(draws != nullptr);
    EXPECT_EQ(draws[0].vertexCount, 6u);
}

TEST_CASE(rhi_null_crc_is_deterministic_and_sensitive)
{
    auto run = [](std::uint32_t rgba) {
        CtRenderDeviceNull dev(CtRhiSize{32, 32});
        CtRhiError err = CtRhiError::kOk;
        auto pipe = dev.createPipeline(CtRhiPipelineDesc{}, err);
        CtRhiVertex quad[6];
        makeQuad(quad, 1, 2, 3, 4, rgba);
        dev.beginFrame(nullptr);
        dev.uploadVertices(quad, 6);
        CtRhiDrawCmd cmd;
        cmd.pipeline = pipe.get();
        cmd.vertexCount = 6;
        cmd.scissor = CtRhiRect{0, 0, 32, 32};
        dev.draw(&cmd, 1);
        dev.endFrame();
        return dev.capturedVertexCrc();
    };

    const std::uint32_t a = run(0xFF00FF00u);
    const std::uint32_t b = run(0xFF00FF00u);
    const std::uint32_t c = run(0xFFFF0000u); // one byte differs
    EXPECT_EQ(a, b);       // deterministic
    EXPECT_TRUE(a != c);   // sensitive to a single channel change
}

TEST_CASE(rhi_null_frame_contract_counts)
{
    CtRenderDeviceNull dev(CtRhiSize{16, 16});
    EXPECT_EQ(dev.beginFrameCount(), 0u);
    EXPECT_EQ(dev.endFrameCount(), 0u);
    EXPECT_EQ(dev.presentCount(), 0u);
    EXPECT_EQ(dev.blitCount(), 0u);

    EXPECT_EQ(static_cast<int>(dev.beginFrame(nullptr)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev.endFrame()),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev.blitColorTargetToBackbuffer(
                  CtRhiRect{0, 0, 4, 4})),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev.present()),
              static_cast<int>(CtRhiError::kOk));

    EXPECT_EQ(dev.beginFrameCount(), 1u);
    EXPECT_EQ(dev.endFrameCount(), 1u);
    EXPECT_EQ(dev.blitCount(), 1u);
    EXPECT_EQ(dev.presentCount(), 1u);
    EXPECT_EQ(dev.lastBlitDirtyHint().width, 4);
}

TEST_CASE(rhi_null_end_frame_without_begin_is_rejected)
{
    CtRenderDeviceNull dev(CtRhiSize{16, 16});
    EXPECT_EQ(static_cast<int>(dev.endFrame()),
              static_cast<int>(CtRhiError::kNotInitialized));
}

TEST_CASE(rhi_null_failure_injection_present)
{
    // Drives the J2 rule without a real window: a failed present must be
    // observable so CtBackingStore keeps the damage and retries.
    CtRenderDeviceNull dev(CtRhiSize{16, 16});
    dev.failNextPresent();
    EXPECT_EQ(static_cast<int>(dev.present()),
              static_cast<int>(CtRhiError::kSwapChainFailure));
    EXPECT_EQ(dev.presentCount(), 0u); // the failure did not count
    EXPECT_EQ(static_cast<int>(dev.present()),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(dev.presentCount(), 1u);
}

TEST_CASE(rhi_null_failure_injection_begin_frame)
{
    CtRenderDeviceNull dev(CtRhiSize{16, 16});
    dev.failNextBeginFrame();
    EXPECT_EQ(static_cast<int>(dev.beginFrame(nullptr)),
              static_cast<int>(CtRhiError::kDeviceCreationFailed));
    EXPECT_EQ(dev.beginFrameCount(), 0u);
    // The next frame is unaffected.
    EXPECT_EQ(static_cast<int>(dev.beginFrame(nullptr)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(dev.beginFrameCount(), 1u);
}

TEST_CASE(rhi_null_failure_injection_create_texture)
{
    CtRenderDeviceNull dev(CtRhiSize{16, 16});
    CtRhiError err = CtRhiError::kOk;
    dev.failNextCreateTexture();
    CtRhiTextureDesc d;
    d.width = 4;
    d.height = 4;
    auto tex = dev.createTexture(d, err);
    EXPECT_TRUE(tex == nullptr);
    EXPECT_EQ(static_cast<int>(err),
              static_cast<int>(CtRhiError::kOutOfDeviceMemory));
}

TEST_CASE(rhi_null_readback_is_unsupported_but_reachable)
{
    // kReadbackUnsupported must be a REACHABLE value, not a dead branch.
    CtRenderDeviceNull dev(CtRhiSize{16, 16});
    crisp::rhi::CtRhiReadback rb;
    EXPECT_EQ(static_cast<int>(dev.readRenderTarget(rb)),
              static_cast<int>(CtRhiError::kReadbackUnsupported));
    EXPECT_TRUE(rb.pixels == nullptr);
}

TEST_CASE(rhi_null_resize_and_identity)
{
    CtRenderDeviceNull dev(CtRhiSize{16, 16});
    EXPECT_EQ(static_cast<int>(dev.api()), static_cast<int>(CtRhiApi::kNull));
    EXPECT_FALSE(dev.supports(CtRhiFeature::kTextureReadback));
    EXPECT_EQ(static_cast<int>(dev.resizeTarget(8, 8)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev.resizeTarget(-1, 8)),
              static_cast<int>(CtRhiError::kTargetSizeInvalid));
}

TEST_CASE(rhi_factory_creates_null_and_ref_and_rejects_others)
{
    CtRhiError err = CtRhiError::kOk;

    CtRhiDeviceDesc nullDesc;
    nullDesc.api = CtRhiApi::kNull;
    nullDesc.surfaceSize = CtRhiSize{32, 32};
    auto nullDev = createRenderDevice(nullDesc, err);
    EXPECT_TRUE(nullDev != nullptr);
    EXPECT_EQ(static_cast<int>(err), static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(nullDev->api()),
              static_cast<int>(CtRhiApi::kNull));

    CtRhiDeviceDesc refDesc;
    refDesc.api = CtRhiApi::kRef;
    refDesc.surfaceSize = CtRhiSize{32, 32};
    auto refDev = createRenderDevice(refDesc, err);
    EXPECT_TRUE(refDev != nullptr);
    EXPECT_EQ(static_cast<int>(refDev->api()),
              static_cast<int>(CtRhiApi::kRef));

    // RHI2 built the D3D11 backend, so the result is now environment
    // dependent: either a real device, or a clean, reportable failure the
    // caller can degrade on. Both outcomes satisfy the factory contract.
    CtRhiDeviceDesc d3dDesc;
    d3dDesc.api = CtRhiApi::kD3D11;
    d3dDesc.surfaceSize = CtRhiSize{32, 32};
    CtRhiError d3dErr = CtRhiError::kOk;
    auto d3dDev = createRenderDevice(d3dDesc, d3dErr);
    if (d3dDev) {
        EXPECT_EQ(static_cast<int>(d3dDev->api()),
                  static_cast<int>(CtRhiApi::kD3D11));
        EXPECT_EQ(static_cast<int>(d3dErr), static_cast<int>(CtRhiError::kOk));
    } else {
        // No GPU / no WARP: must be a DEFINED error, never a silent null.
        EXPECT_TRUE(d3dErr != CtRhiError::kOk);
    }

    // RHI4: OpenGL is environment dependent (real device or a clean, defined
    // error). Both outcomes satisfy the factory contract; rhi_tests stays
    // GPU-free and never links the GL backend.
    CtRhiDeviceDesc glDesc;
    glDesc.api = CtRhiApi::kOpenGL;
    glDesc.surfaceSize = CtRhiSize{32, 32};
    CtRhiError glErr = CtRhiError::kOk;
    auto glDev = createRenderDevice(glDesc, glErr);
    if (glDev) {
        EXPECT_EQ(static_cast<int>(glDev->api()),
                  static_cast<int>(CtRhiApi::kOpenGL));
        EXPECT_EQ(static_cast<int>(glErr), static_cast<int>(CtRhiError::kOk));
    } else {
        EXPECT_TRUE(glErr != CtRhiError::kOk);
    }

    // A zero-sized target is refused up front.
    CtRhiDeviceDesc badDesc;
    badDesc.api = CtRhiApi::kNull;
    badDesc.surfaceSize = CtRhiSize{0, 32};
    auto badDev = createRenderDevice(badDesc, err);
    EXPECT_TRUE(badDev == nullptr);
    EXPECT_EQ(static_cast<int>(err),
              static_cast<int>(CtRhiError::kTargetSizeInvalid));
}


TEST_CASE(rhi_null_rejects_a_foreign_thread)
{
    // Thread contract (AGENTS.md principle 4): the device belongs to its
    // creating thread. A foreign thread must be refused, not silently
    // corrupt the capture.
#ifndef NDEBUG
    EXPECT_TRUE(true); // Debug: assertSameThread aborts by contract.
#else
    CtRenderDeviceNull dev(CtRhiSize{16, 16});
    CtRhiError foreignErr = CtRhiError::kOk;

    std::thread worker([&] { foreignErr = dev.beginFrame(nullptr); });
    worker.join();

    EXPECT_EQ(static_cast<int>(foreignErr),
              static_cast<int>(CtRhiError::kNotInitialized));
    // The owner thread still works.
    EXPECT_EQ(static_cast<int>(dev.beginFrame(nullptr)),
              static_cast<int>(CtRhiError::kOk));
#endif
}

TEST_CASE(rhi_null_rejects_a_reentrant_frame)
{
    CtRenderDeviceNull dev(CtRhiSize{16, 16});
    EXPECT_EQ(static_cast<int>(dev.beginFrame(nullptr)),
              static_cast<int>(CtRhiError::kOk));
    // A second beginFrame without endFrame is a contract breach.
    EXPECT_EQ(static_cast<int>(dev.beginFrame(nullptr)),
              static_cast<int>(CtRhiError::kResourceLimit));
    EXPECT_EQ(static_cast<int>(dev.endFrame()),
              static_cast<int>(CtRhiError::kOk));
}

TEST_CASE(rhi6_null_multi_target_defaults)
{
    CtRenderDeviceNull dev(CtRhiSize{16, 16});
    CtRhiSurfaceHandle handle{};
    CtRhiSurfaceId id = crisp::rhi::kNoSurfaceId;
    EXPECT_EQ(static_cast<int>(dev.registerSurface(handle, id)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_TRUE(id == crisp::rhi::kPrimarySurfaceId);
    EXPECT_EQ(static_cast<int>(dev.selectSurface(id)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev.selectSurface(crisp::rhi::kNoSurfaceId)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev.unregisterSurface(id)),
              static_cast<int>(CtRhiError::kOk));
    EXPECT_EQ(static_cast<int>(dev.unregisterSurface(7)),
              static_cast<int>(CtRhiError::kUnsupportedOperation));
    EXPECT_EQ(static_cast<int>(dev.selectSurface(7)),
              static_cast<int>(CtRhiError::kUnsupportedOperation));
}

TEST_CASE(rhi7_linear_to_srgb_golden_table)
{
    const std::uint8_t linear[] = {
        0, 1, 2, 12, 16, 47, 48, 63, 64, 100, 127, 128, 188, 200, 254, 255};
    const std::uint8_t expected[] = {
        0, 13, 22, 61, 71, 119, 120, 136, 137, 168, 187, 188, 223, 229, 255, 255};
    for (std::size_t i = 0; i < 16; ++i) {
        EXPECT_EQ(static_cast<int>(crisp::rhi::linearToSrgb8(linear[i])),
                  static_cast<int>(expected[i]));
    }
    for (int i = 1; i <= 255; ++i) {
        const auto prev = crisp::rhi::linearToSrgb8(
            static_cast<std::uint8_t>(i - 1));
        const auto curr = crisp::rhi::linearToSrgb8(static_cast<std::uint8_t>(i));
        EXPECT_TRUE(curr >= prev);
    }
}

TEST_CASE(rhi7_srgb_round_trip_within_one)
{
    for (int i = 0; i <= 255; ++i) {
        const auto encoded = crisp::rhi::linearToSrgb8(static_cast<std::uint8_t>(i));
        const auto decoded = crisp::rhi::srgbToLinear8(encoded);
        const int delta = static_cast<int>(decoded) - i;
        EXPECT_TRUE(delta <= 1 && delta >= -1);
    }
}

TEST_CASE(rhi7_encode_premultiplied_golden)
{
    EXPECT_EQ(crisp::rhi::encodePremultiplied(0u), 0u);
    EXPECT_EQ(crisp::rhi::encodePremultiplied(0xFF0000FFu), 0xFF0000FFu);
    EXPECT_EQ(crisp::rhi::encodePremultiplied(0x80000080u), 0x80000080u);
    EXPECT_EQ(crisp::rhi::encodePremultiplied(0x40202020u), 0x402F2F2Fu);
    EXPECT_EQ(crisp::rhi::encodePremultiplied(0x40808080u), 0x40404040u);
}

TEST_CASE(rhi7_null_captures_the_color_target_format)
{
    CtRenderDeviceNull dev(CtRhiSize{16, 16});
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

TEST_CASE(rhi7_null_rejects_unknown_formats_without_partial_state)
{
    CtRenderDeviceNull dev(CtRhiSize{8, 8});
    CtRhiError err = CtRhiError::kOk;
    CtRhiTextureDesc td;
    td.width = 8;
    td.height = 8;
    td.format = static_cast<CtRhiPixelFormat>(99);
    auto tex = dev.createTexture(td, err);
    EXPECT_TRUE(tex == nullptr);
    EXPECT_EQ(static_cast<int>(err),
              static_cast<int>(CtRhiError::kUnsupportedFormat));

    CtRhiPipelineDesc pd;
    pd.colorFormat = static_cast<CtRhiPixelFormat>(99);
    auto pipe = dev.createPipeline(pd, err);
    EXPECT_TRUE(pipe == nullptr);
    EXPECT_EQ(static_cast<int>(err),
              static_cast<int>(CtRhiError::kUnsupportedFormat));

    // T7: a rejected resource must leave no observable state behind.
    EXPECT_EQ(static_cast<int>(dev.capturedFormatForTest()),
              static_cast<int>(CtRhiPixelFormat::kRgba8Unorm));
    EXPECT_EQ(dev.beginFrameCount(), 0u);
    EXPECT_EQ(dev.endFrameCount(), 0u);
}

TEST_CASE(rhi7_null_hot_frame_path_does_not_allocate)
{
    // C: steady-state null frames must stay heap-free for both formats.
    CtRenderDeviceNull dev(CtRhiSize{32, 24});
    CtRhiError err = CtRhiError::kOk;
    CtRhiTextureDesc td;
    td.width = 32;
    td.height = 24;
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

    runNullFrames(dev, plainTarget.get(), plainPipe.get(), 1);
    runNullFrames(dev, srgbTarget.get(), srgbPipe.get(), 1);

    const std::size_t before = rhiAllocCount().load(std::memory_order_relaxed);
    for (int i = 0; i < 64; ++i) {
        runNullFrames(dev, plainTarget.get(), plainPipe.get(), 1);
        runNullFrames(dev, srgbTarget.get(), srgbPipe.get(), 1);
    }
    const std::size_t after = rhiAllocCount().load(std::memory_order_relaxed);
    EXPECT_EQ(after - before, 0u);
    EXPECT_EQ(static_cast<int>(dev.capturedFormatForTest()),
              static_cast<int>(CtRhiPixelFormat::kRgba8UnormSrgb));
}
