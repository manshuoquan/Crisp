// ct_render_device_ref.cpp - CPU reference rasterizer (crisp::rhi).
//
// Software-rasterizes the SAME vertex stream the GPU backend receives, using
// the SAME frame semantics (docs/ui/11-rhi-architecture.md section 4A.3):
//   - the color target PERSISTS across frames (no per-frame clear);
//   - a frame only writes the damage/scissor rect;
//   - premultiplied-alpha blending;
//   - NEAREST sampling with clamp-to-edge.
//
// Part of the CRISP project. Pure C++17, zero Qt/Win32 dependency.

#include "ct_render_device_ref.h"

#include <algorithm>
#include <cmath>
#include <new>

namespace crisp::rhi {

class CtRefTexture final : public CtRhiTexture {
public:
    CtRefTexture(const CtRhiTextureDesc& d, std::size_t bytes)
        : m_desc(d), m_pixels(bytes, 0) {}

    const CtRhiTextureDesc& desc() const noexcept override { return m_desc; }

    std::uint8_t* data() noexcept { return m_pixels.data(); }
    const std::uint8_t* data() const noexcept { return m_pixels.data(); }
    int bytesPerPixel() const noexcept {
        return m_desc.format == CtRhiPixelFormat::kR8Unorm ? 1 : 4;
    }

private:
    CtRhiTextureDesc m_desc;
    std::vector<std::uint8_t> m_pixels;
};

namespace {

class CtRefBuffer final : public CtRhiBuffer {
public:
    explicit CtRefBuffer(const CtRhiBufferDesc& d) : m_desc(d) {}
    const CtRhiBufferDesc& desc() const noexcept override { return m_desc; }

private:
    CtRhiBufferDesc m_desc;
};

class CtRefPipeline final : public CtRhiPipeline {
public:
    explicit CtRefPipeline(const CtRhiPipelineDesc& d) : m_desc(d) {}
    const CtRhiPipelineDesc& desc() const noexcept { return m_desc; }

private:
    CtRhiPipelineDesc m_desc;
};

/// Premultiplied "src over dst" on an RGBA8 destination.
inline void blendPremultiplied(std::uint8_t* dst, std::uint32_t rgba) noexcept {
    const std::uint32_t sa = (rgba >> 24) & 0xFFu;
    if (sa == 0)
        return;
    if (sa == 255) {
        dst[0] = static_cast<std::uint8_t>(rgba & 0xFFu);
        dst[1] = static_cast<std::uint8_t>((rgba >> 8) & 0xFFu);
        dst[2] = static_cast<std::uint8_t>((rgba >> 16) & 0xFFu);
        dst[3] = 255;
        return;
    }
    const std::uint32_t inv = 255u - sa;
    const auto mix = [inv](std::uint8_t d, std::uint32_t s) noexcept {
        const std::uint32_t v =
            s + (static_cast<std::uint32_t>(d) * inv) / 255u;
        return static_cast<std::uint8_t>(v > 255u ? 255u : v);
    };
    dst[0] = mix(dst[0], rgba & 0xFFu);
    dst[1] = mix(dst[1], (rgba >> 8) & 0xFFu);
    dst[2] = mix(dst[2], (rgba >> 16) & 0xFFu);
    dst[3] = mix(dst[3], sa);
}


/// Coverage test with a TOP-LEFT rule.
///
/// A naive "all edge functions share a sign" test lets both triangles of a
/// quad claim the shared diagonal pixels, so a semi-transparent quad gets
/// blended TWICE along the seam (caught by
/// rhi_ref_premultiplied_alpha_blends). The top-left rule assigns each
/// boundary pixel to exactly one triangle:
///   - an edge whose normal points right/down counts a zero as INSIDE;
///   - an edge pointing left/up counts a zero as OUTSIDE.
/// That is the standard D3D/OpenGL fill convention.
inline bool coversPixel(float ax, float ay, float bx, float by, float cx,
                        float cy, int px, int py) noexcept {
    const float sx = static_cast<float>(px) + 0.5f;
    const float sy = static_cast<float>(py) + 0.5f;

    // Edge i is (start -> end); the normal used for the tie-break is the
    // edge direction (dy, -dx): right/down means isTopLeft.
    const auto edgeValue = [](float x0, float y0, float x1, float y1,
                              float px2, float py2) noexcept {
        return (px2 - x0) * (y1 - y0) - (py2 - y0) * (x1 - x0);
    };
    const auto isTopLeft = [](float x0, float y0, float x1, float y1) noexcept {
        const float dx = x1 - x0;
        const float dy = y1 - y0;
        // Top edge: horizontal going right. Left edge: vertical going down.
        return dy > 0.0f || (dy == 0.0f && dx < 0.0f);
    };

    // Winding determines the sign convention; normalize to positive area.
    const float area = edgeValue(ax, ay, bx, by, cx, cy);
    if (area == 0.0f)
        return false; // degenerate triangle: no coverage
    const float sign = area > 0.0f ? 1.0f : -1.0f;

    const float e0 = sign * edgeValue(ax, ay, bx, by, sx, sy);
    const float e1 = sign * edgeValue(bx, by, cx, cy, sx, sy);
    const float e2 = sign * edgeValue(cx, cy, ax, ay, sx, sy);

    const auto accept = [](float e, bool topLeft) noexcept {
        return topLeft ? (e > 0.0f || e == 0.0f) : (e > 0.0f);
    };

    return accept(e0, isTopLeft(ax, ay, bx, by)) &&
           accept(e1, isTopLeft(bx, by, cx, cy)) &&
           accept(e2, isTopLeft(cx, cy, ax, ay));
}

} // namespace

CtRenderDeviceRef::CtRenderDeviceRef(const CtRhiSize& surfaceSize) noexcept
    : m_size(surfaceSize) {
    try {
        m_target.assign(static_cast<std::size_t>(surfaceSize.width) *
                            static_cast<std::size_t>(surfaceSize.height) * 4u,
                        0);
        m_vertices.reserve(kMaxVertices);
    } catch (...) {
        m_target.clear();
        m_size = CtRhiSize{0, 0};
    }
}

CtRenderDeviceRef::~CtRenderDeviceRef() = default;

bool CtRenderDeviceRef::supports(CtRhiFeature f) const noexcept {
    // ALL-BITS semantics, matching CtRenderDeviceNull: a device supports a
    // COMBINED mask only when it supports every bit in it.
    if (f == CtRhiFeature::kNone)
        return true;
    // This device can read its target back but has no multisampling.
    return !hasFeature(f, CtRhiFeature::kMsaa);
}

CtRhiError CtRenderDeviceRef::attachSurface(
    const CtRhiSurfaceHandle& /*h*/) noexcept {
    return CtRhiError::kOk;
}

void CtRenderDeviceRef::detachSurface() noexcept {}

void CtRenderDeviceRef::clearTarget() noexcept {
    std::fill(m_target.begin(), m_target.end(), static_cast<std::uint8_t>(0));
}

CtRhiError CtRenderDeviceRef::resizeTarget(int w, int h) noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    if (w <= 0 || h <= 0)
        return CtRhiError::kTargetSizeInvalid;
    try {
        m_size = CtRhiSize{w, h};
        m_target.assign(static_cast<std::size_t>(w) *
                            static_cast<std::size_t>(h) * 4u,
                        0);
    } catch (...) {
        m_target.clear();
        m_size = CtRhiSize{0, 0};
        return CtRhiError::kOutOfDeviceMemory;
    }
    return CtRhiError::kOk;
}

std::unique_ptr<CtRhiTexture> CtRenderDeviceRef::createTexture(
    const CtRhiTextureDesc& d, CtRhiError& err) noexcept {
    if (!m_affinity.assertSameThread()) {
        err = CtRhiError::kNotInitialized;
        return nullptr;
    }
    if (d.width <= 0 || d.height <= 0) {
        err = CtRhiError::kTargetSizeInvalid;
        return nullptr;
    }
    if (d.format != CtRhiPixelFormat::kRgba8Unorm &&
        d.format != CtRhiPixelFormat::kR8Unorm &&
        d.format != CtRhiPixelFormat::kRgba8UnormSrgb) {
        err = CtRhiError::kUnsupportedFormat;
        return nullptr;
    }
    try {
        const std::size_t bpp =
            d.format == CtRhiPixelFormat::kR8Unorm ? 1u : 4u;
        err = CtRhiError::kOk;
        return std::unique_ptr<CtRhiTexture>(
            new CtRefTexture(d, static_cast<std::size_t>(d.width) *
                                    static_cast<std::size_t>(d.height) * bpp));
    } catch (...) {
        err = CtRhiError::kOutOfDeviceMemory;
        return nullptr;
    }
}

std::unique_ptr<CtRhiBuffer> CtRenderDeviceRef::createBuffer(
    const CtRhiBufferDesc& d, CtRhiError& err) noexcept {
    try {
        err = CtRhiError::kOk;
        return std::unique_ptr<CtRhiBuffer>(new CtRefBuffer(d));
    } catch (...) {
        err = CtRhiError::kOutOfDeviceMemory;
        return nullptr;
    }
}

std::unique_ptr<CtRhiPipeline> CtRenderDeviceRef::createPipeline(
    const CtRhiPipelineDesc& d, CtRhiError& err) noexcept {
    // RHI7: reject unknown formats at the boundary instead of silently
    // treating them as UNORM (T7).
    if (d.colorFormat != CtRhiPixelFormat::kRgba8Unorm &&
        d.colorFormat != CtRhiPixelFormat::kR8Unorm &&
        d.colorFormat != CtRhiPixelFormat::kRgba8UnormSrgb) {
        err = CtRhiError::kUnsupportedFormat;
        return nullptr;
    }
    try {
        err = CtRhiError::kOk;
        return std::unique_ptr<CtRhiPipeline>(new CtRefPipeline(d));
    } catch (...) {
        err = CtRhiError::kOutOfDeviceMemory;
        return nullptr;
    }
}

CtRhiError CtRenderDeviceRef::beginFrame(
    CtRhiTexture* colorTarget) noexcept {
    // Thread guard: the device belongs to its creating thread.
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    if (m_inFrame)
        return CtRhiError::kResourceLimit; // re-entrant frame
    // The target persists: NO clear here (section 4A.3).
    m_targetFormat = colorTarget ? colorTarget->desc().format
                                 : CtRhiPixelFormat::kRgba8Unorm;
    m_vertices.clear();
    m_streamBase = nullptr;
    m_streamCount = 0;
    m_inFrame = true;
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceRef::uploadVertices(const CtRhiVertex* verts,
                                             std::uint32_t count) noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    // The segment cap matches the fixed streaming buffer a GPU backend has;
    // accepting more here would make the reference device diverge.
    if (!verts || count == 0 || count > kMaxVertices)
        return CtRhiError::kResourceLimit;
    try {
        m_vertices.assign(verts, verts + count); // one segment at a time
        if (m_targetFormat == CtRhiPixelFormat::kRgba8UnormSrgb) {
            for (auto& vertex : m_vertices)
                vertex.rgba = encodePremultiplied(vertex.rgba);
        }
        m_streamBase = m_vertices.data();
        m_streamCount = count;
    } catch (...) {
        return CtRhiError::kOutOfDeviceMemory;
    }
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceRef::uploadTexture(CtRhiTexture& tex,
                                            const CtRhiRect& region,
                                            const void* pixels,
                                            std::size_t bytesPerRow) noexcept {
    // A texture from ANOTHER backend would make a static_cast down here
    // undefined behaviour. dynamic_cast is the honest check (RTTI is enabled
    // in this build) and the cost is irrelevant on the upload path.
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    auto* t = dynamic_cast<CtRefTexture*>(&tex);
    if (!t)
        return CtRhiError::kUnsupportedFormat;
    if (!pixels)
        return CtRhiError::kResourceLimit;
    const int bpp = t->bytesPerPixel();
    const int texW = t->desc().width;
    const int texH = t->desc().height;
    // Overflow-safe bounds check (x + width could wrap).
    if (region.x < 0 || region.y < 0 || region.width <= 0 ||
        region.height <= 0 || region.x > texW || region.y > texH ||
        region.width > texW - region.x || region.height > texH - region.y)
        return CtRhiError::kResourceLimit;

    auto* dstBase = t->data();
    const auto* src = static_cast<const std::uint8_t*>(pixels);
    for (int row = 0; row < region.height; ++row) {
        std::uint8_t* dst =
            dstBase + (static_cast<std::size_t>(region.y + row) *
                           static_cast<std::size_t>(texW) +
                       static_cast<std::size_t>(region.x)) *
                          static_cast<std::size_t>(bpp);
        const std::uint8_t* srcRow =
            src + static_cast<std::size_t>(row) * bytesPerRow;
        std::copy(srcRow,
                  srcRow + static_cast<std::size_t>(region.width) *
                               static_cast<std::size_t>(bpp),
                  dst);
    }
    return CtRhiError::kOk;
}

void CtRenderDeviceRef::shadePixel(std::uint8_t* px, const CtRhiVertex& a,
                                   const CtRhiVertex& b, const CtRhiVertex& c,
                                   const CtRefBary& bary, int x, int y,
                                   const CtRefTexture* tex) noexcept {
    float w[3];
    bary.weights(x, y, w);

    // Per-vertex colour interpolation, matching the GPU pipeline.
    const auto interp = [&](int shift) {
        const float v = w[0] * static_cast<float>((a.rgba >> shift) & 0xFFu) +
                        w[1] * static_cast<float>((b.rgba >> shift) & 0xFFu) +
                        w[2] * static_cast<float>((c.rgba >> shift) & 0xFFu);
        const float cl = v < 0.0f ? 0.0f : (v > 255.0f ? 255.0f : v);
        return static_cast<std::uint32_t>(cl + 0.5f);
    };
    std::uint32_t rgba =
        interp(0) | (interp(8) << 8) | (interp(16) << 16) | (interp(24) << 24);

    if (tex) {
        // Interpolate the VERTEX UVs (audit M4). Sampling by screen position
        // made the reference device disagree with every textured draw.
        const int tw = tex->desc().width;
        const int th = tex->desc().height;
        const float u = w[0] * a.u + w[1] * b.u + w[2] * c.u;
        const float v = w[0] * a.v + w[1] * b.v + w[2] * c.v;
        int tx = static_cast<int>(u * static_cast<float>(tw));
        int ty = static_cast<int>(v * static_cast<float>(th));
        tx = tx < 0 ? 0 : (tx >= tw ? tw - 1 : tx);
        ty = ty < 0 ? 0 : (ty >= th ? th - 1 : ty);
        const std::uint8_t cov =
            tex->data()[static_cast<std::size_t>(ty) *
                            static_cast<std::size_t>(tw) +
                        static_cast<std::size_t>(tx)];
        const std::uint32_t a8 = (rgba >> 24) & 0xFFu;
        const std::uint32_t scaledA = a8 * cov / 255u;
        rgba = ((rgba & 0x00FFFFFFu) * cov / 255u) | ((scaledA & 0xFFu) << 24);
    }
    blendPremultiplied(px, rgba);
}

bool CtRenderDeviceRef::setupTriangle(const CtRhiVertex& a,
                                      const CtRhiVertex& b,
                                      const CtRhiVertex& c, int sx0, int sy0,
                                      int sx1, int sy1, CtRefBary& bary,
                                      int box[4]) noexcept {
    // Non-finite geometry: float -> int would be undefined behaviour.
    if (!std::isfinite(a.x) || !std::isfinite(a.y) || !std::isfinite(b.x) ||
        !std::isfinite(b.y) || !std::isfinite(c.x) || !std::isfinite(c.y))
        return false;

    const float minX = std::min(std::min(a.x, b.x), c.x);
    const float maxX = std::max(std::max(a.x, b.x), c.x);
    const float minY = std::min(std::min(a.y, b.y), c.y);
    const float maxY = std::max(std::max(a.y, b.y), c.y);

    // floor/ceil (not truncation) so negative coordinates stay correct.
    box[0] = std::max(static_cast<int>(std::floor(minX)), sx0);
    box[1] = std::min(static_cast<int>(std::ceil(maxX)), sx1);
    box[2] = std::max(static_cast<int>(std::floor(minY)), sy0);
    box[3] = std::min(static_cast<int>(std::ceil(maxY)), sy1);
    if (box[1] <= box[0] || box[3] <= box[2])
        return false;

    const float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    if (area == 0.0f)
        return false; // degenerate triangle
    bary.invArea = 1.0f / area;
    bary.x0 = a.x;
    bary.y0 = a.y;
    bary.x1 = b.x;
    bary.y1 = b.y;
    bary.x2 = c.x;
    bary.y2 = c.y;
    return true;
}

void CtRenderDeviceRef::rasterizeTriangle(const CtRhiVertex& a,
                                          const CtRhiVertex& b,
                                          const CtRhiVertex& c,
                                          const CtRhiTexture* tex, int sx0,
                                          int sy0, int sx1, int sy1) noexcept {
    CtRefBary bary;
    int box[4];
    if (!setupTriangle(a, b, c, sx0, sy0, sx1, sy1, bary, box))
        return;

    const auto* refTex = dynamic_cast<const CtRefTexture*>(tex);
    const int targetW = m_size.width;

    for (int y = box[2]; y < box[3]; ++y) {
        std::uint8_t* row = m_target.data() +
                            (static_cast<std::size_t>(y) *
                                 static_cast<std::size_t>(targetW) +
                             static_cast<std::size_t>(box[0])) *
                                4u;
        for (int x = box[0]; x < box[1]; ++x, row += 4) {
            if (!coversPixel(a.x, a.y, b.x, b.y, c.x, c.y, x, y))
                continue;
            shadePixel(row, a, b, c, bary, x, y, refTex);
        }
    }
}

void CtRenderDeviceRef::draw(const CtRhiDrawCmd* cmds,
                             std::size_t count) noexcept {
    if (!m_affinity.assertSameThread())
        return;
    // Frame strictness: draw is only valid inside beginFrame/endFrame.
    if (!cmds || m_target.empty() || m_vertices.empty() || !m_inFrame)
        return;
    const int targetW = m_size.width;
    const int targetH = m_size.height;

    for (std::size_t c = 0; c < count; ++c) {
        const CtRhiDrawCmd& cmd = cmds[c];
        if (!cmd.pipeline || !dynamic_cast<const CtRefPipeline*>(cmd.pipeline))
            continue;
        const auto* tex = cmd.texture
                              ? dynamic_cast<const CtRefTexture*>(cmd.texture)
                              : nullptr;
        if (cmd.texture && !tex)
            continue; // foreign texture

        const int sx0 = std::max(cmd.scissor.x, 0);
        const int sy0 = std::max(cmd.scissor.y, 0);
        const int sx1 = std::min(cmd.scissor.x + cmd.scissor.width, targetW);
        const int sy1 = std::min(cmd.scissor.y + cmd.scissor.height, targetH);
        if (sx1 <= sx0 || sy1 <= sy0)
            continue;

        // Overflow-safe range check (firstVertex + count could wrap).
        if (cmd.firstVertex > m_streamCount ||
            cmd.vertexCount > m_streamCount - cmd.firstVertex)
            continue;

        const CtRhiVertex* base = m_vertices.data() + cmd.firstVertex;
        for (std::uint32_t i = 0; i + 2 < cmd.vertexCount; i += 3)
            rasterizeTriangle(base[i], base[i + 1], base[i + 2], tex, sx0, sy0,
                              sx1, sy1);
    }
}

CtRhiError CtRenderDeviceRef::endFrame() noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    if (!m_inFrame)
        return CtRhiError::kNotInitialized;
    m_inFrame = false;
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceRef::blitColorTargetToBackbuffer(
    const CtRhiRect& /*dirtyHint*/) noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    // No swap chain: the target IS the displayed image.
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceRef::present() noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceRef::readRenderTarget(CtRhiReadback& out) noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    if (m_target.empty())
        return CtRhiError::kReadbackUnsupported;
    out.pixels = m_target.data();
    out.width = m_size.width;
    out.height = m_size.height;
    // RHI7: only an explicit sRGB target changes the reported format.
    // kR8Unorm color targets keep the legacy RGBA8 report (D4).
    out.format = m_targetFormat == CtRhiPixelFormat::kRgba8UnormSrgb
                     ? CtRhiPixelFormat::kRgba8UnormSrgb
                     : CtRhiPixelFormat::kRgba8Unorm;
    out.bytesPerRow = bytesPerRow();
    return CtRhiError::kOk;
}

const std::uint8_t* CtRenderDeviceRef::pixels() const noexcept {
    return m_target.empty() ? nullptr : m_target.data();
}

CtRhiPixelFormat CtRenderDeviceRef::capturedFormatForTest() const noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiPixelFormat::kRgba8Unorm;
    return m_targetFormat;
}

} // namespace crisp::rhi
