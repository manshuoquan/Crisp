// ct_render_device_null.cpp - headless capture device implementation
// (crisp::rhi). See docs/ui/11-rhi-architecture.md section 4A.2.
//
// Part of the CRISP project. Pure C++17, zero Qt/Win32 dependency.

#include "ct_render_device_null.h"

#include <memory>
#include <utility>

namespace crisp::rhi {

namespace {

/// Allocate with regular new/delete pairing so ASan sees a matched pair.
/// Returns nullptr on allocation failure instead of propagating out of noexcept APIs.
template <typename T, typename... Args>
std::unique_ptr<T> makeNoThrow(Args&&... args) noexcept {
    try {
        return std::make_unique<T>(std::forward<Args>(args)...);
    } catch (...) {
        return nullptr;
    }
}

/// Minimal CRC32 (IEEE 802.3) over the vertex stream. Deterministic, no
/// allocation - it is a test fingerprint, not a security primitive.
std::uint32_t crc32Vertices(const CtRhiVertex* verts, std::size_t count) {
    std::uint32_t crc = 0xFFFFFFFFu;
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(verts);
    const std::size_t total = count * sizeof(CtRhiVertex);
    for (std::size_t i = 0; i < total; ++i) {
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

/// Resource handle with no GPU counterpart.
class CtNullTexture final : public CtRhiTexture {
public:
    explicit CtNullTexture(const CtRhiTextureDesc& d) : m_desc(d) {}
    const CtRhiTextureDesc& desc() const noexcept override { return m_desc; }

private:
    CtRhiTextureDesc m_desc;
};

class CtNullBuffer final : public CtRhiBuffer {
public:
    explicit CtNullBuffer(const CtRhiBufferDesc& d) : m_desc(d) {}
    const CtRhiBufferDesc& desc() const noexcept override { return m_desc; }

private:
    CtRhiBufferDesc m_desc;
};

class CtNullPipeline final : public CtRhiPipeline {};

} // namespace

CtRenderDeviceNull::CtRenderDeviceNull(const CtRhiSize& surfaceSize) noexcept
    : m_size(surfaceSize) {
    // Reserve once so per-frame capture does not allocate on the hot path.
    try {
        m_vertices.reserve(kMaxVertices);
        m_draws.reserve(64);
    } catch (...) {
        // Degrade to a growing capture buffer; the device still works.
    }
}

CtRenderDeviceNull::~CtRenderDeviceNull() = default;

bool CtRenderDeviceNull::supports(CtRhiFeature f) const noexcept {
    // The Null device can report geometry but not pixels.
    return !hasFeature(f, CtRhiFeature::kTextureReadback) &&
           !hasFeature(f, CtRhiFeature::kMsaa);
}

CtRhiError CtRenderDeviceNull::attachSurface(
    const CtRhiSurfaceHandle& /*h*/) noexcept {
    return CtRhiError::kOk;
}

void CtRenderDeviceNull::detachSurface() noexcept {}

CtRhiError CtRenderDeviceNull::resizeTarget(int w, int h) noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    if (w <= 0 || h <= 0)
        return CtRhiError::kTargetSizeInvalid;
    m_size = CtRhiSize{w, h};
    return CtRhiError::kOk;
}

std::unique_ptr<CtRhiTexture> CtRenderDeviceNull::createTexture(
    const CtRhiTextureDesc& d, CtRhiError& err) noexcept {
    if (!m_affinity.assertSameThread()) {
        err = CtRhiError::kNotInitialized;
        return nullptr;
    }
    if (m_failCreateTexture) {
        m_failCreateTexture = false;
        err = CtRhiError::kOutOfDeviceMemory;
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
    err = CtRhiError::kOk;
    // Allocation can still fail: report it instead of handing back a null
    // pointer with kOk (the factory contract is "nullptr + err").
    auto tex = makeNoThrow<CtNullTexture>(d);
    if (!tex)
        err = CtRhiError::kOutOfDeviceMemory;
    return tex;
}

std::unique_ptr<CtRhiBuffer> CtRenderDeviceNull::createBuffer(
    const CtRhiBufferDesc& d, CtRhiError& err) noexcept {
    err = CtRhiError::kOk;
    auto buf = makeNoThrow<CtNullBuffer>(d);
    if (!buf)
        err = CtRhiError::kOutOfDeviceMemory;
    return buf;
}

std::unique_ptr<CtRhiPipeline> CtRenderDeviceNull::createPipeline(
    const CtRhiPipelineDesc& d, CtRhiError& err) noexcept {
    // RHI7/T7: an unknown format must fail at the boundary, never be silently
    // treated as UNORM.
    if (d.colorFormat != CtRhiPixelFormat::kRgba8Unorm &&
        d.colorFormat != CtRhiPixelFormat::kR8Unorm &&
        d.colorFormat != CtRhiPixelFormat::kRgba8UnormSrgb) {
        err = CtRhiError::kUnsupportedFormat;
        return nullptr;
    }
    err = CtRhiError::kOk;
    auto pipe = makeNoThrow<CtNullPipeline>();
    if (!pipe)
        err = CtRhiError::kOutOfDeviceMemory;
    return pipe;
}

CtRhiError CtRenderDeviceNull::beginFrame(
    CtRhiTexture* colorTarget) noexcept {
    // Thread guard (AGENTS.md principle 4): the device belongs to the thread
    // that created it. Release builds degrade to an error, not a crash.
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    if (m_inFrame)
        return CtRhiError::kResourceLimit; // re-entrant frame: contract breach
    if (m_failBeginFrame) {
        m_failBeginFrame = false;
        return CtRhiError::kDeviceCreationFailed;
    }
    m_capturedFormat = colorTarget ? colorTarget->desc().format
                                   : CtRhiPixelFormat::kRgba8Unorm;
    m_vertices.clear();
    m_draws.clear();
    ++m_beginFrames;
    m_inFrame = true;
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceNull::uploadVertices(const CtRhiVertex* verts,
                                              std::uint32_t count) noexcept {
    if (m_failUploadVertices) {
        m_failUploadVertices = false;
        return CtRhiError::kResourceLimit;
    }
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    // The segment cap is the fixed streaming buffer a GPU backend would have;
    // accepting more here would let the Null device diverge from the others.
    if (!verts || count == 0 || count > kMaxVertices)
        return CtRhiError::kResourceLimit;
    try {
        m_vertices.insert(m_vertices.end(), verts, verts + count);
    } catch (...) {
        return CtRhiError::kOutOfDeviceMemory;
    }
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceNull::uploadTexture(CtRhiTexture& /*tex*/,
                                             const CtRhiRect& /*region*/,
                                             const void* /*pixels*/,
                                             std::size_t /*bytesPerRow*/) noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    return CtRhiError::kOk;
}

void CtRenderDeviceNull::draw(const CtRhiDrawCmd* cmds,
                              std::size_t count) noexcept {
    if (!m_affinity.assertSameThread())
        return;
    if (!cmds)
        return;
    try {
        m_draws.insert(m_draws.end(), cmds, cmds + count);
    } catch (...) {
        // Capture is best-effort; the counts still tell the story.
    }
}

CtRhiError CtRenderDeviceNull::endFrame() noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    if (!m_inFrame)
        return CtRhiError::kNotInitialized;
    m_inFrame = false;
    ++m_endFrames;
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceNull::blitColorTargetToBackbuffer(
    const CtRhiRect& dirtyHint) noexcept {
    ++m_blits;
    m_lastDirtyHint = dirtyHint;
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceNull::present() noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiError::kNotInitialized;
    if (m_failPresent) {
        m_failPresent = false;
        return CtRhiError::kSwapChainFailure;
    }
    ++m_presents;
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceNull::readRenderTarget(
    CtRhiReadback& /*out*/) noexcept {
    // Reachable value (not a dead branch): the Null device has no pixels.
    return CtRhiError::kReadbackUnsupported;
}

const CtRhiVertex* CtRenderDeviceNull::capturedVertices(
    std::uint32_t& count) const noexcept {
    count = static_cast<std::uint32_t>(m_vertices.size());
    return m_vertices.empty() ? nullptr : m_vertices.data();
}

std::uint32_t CtRenderDeviceNull::capturedVertexCrc() const noexcept {
    return crc32Vertices(m_vertices.data(), m_vertices.size());
}

const CtRhiDrawCmd* CtRenderDeviceNull::capturedDraws(
    std::size_t& count) const noexcept {
    count = m_draws.size();
    return m_draws.empty() ? nullptr : m_draws.data();
}

CtRhiPixelFormat CtRenderDeviceNull::capturedFormatForTest() const noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiPixelFormat::kRgba8Unorm;
    return m_capturedFormat;
}

} // namespace crisp::rhi
