#pragma once

// ct_render_device.h - the hardware-API-agnostic device interface
// (crisp::rhi).
//
// LAYERING CONTRACT (docs/ui/11-rhi-architecture.md sections 3.1/3.2):
// this interface must NOT include any crisp::ui header. The RHI paint
// backend is the ONLY place that translates UI command batches into this
// API, which keeps every device testable without a UI.
//
// FRAME MODEL (section 5.0): flush() renders into a PERSISTENT color
// target; present() copies the WHOLE target to the backbuffer and presents.
// The copy is whole-target because the swap effect may not preserve the
// backbuffer across Present - a damage-only copy could leave garbage on
// screen. (The current D3D11 backend uses DXGI_SWAP_EFFECT_DISCARD, which
// does preserve content; the contract stays conservative for any backend.)
//
// Part of the CRISP project. Pure C++17, zero Qt/Win32 dependency.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>

#include "ct_rhi_types.h"

namespace crisp::rhi {

// ---------------------------------------------------------------------------
// Formats, resources, pipelines
// ---------------------------------------------------------------------------

/// Core pixel formats. Values 0/1 are the original RHI1 formats; value 2 is
/// the RHI7 deterministic sRGB-encoded target (docs/ui/15).
enum class CtRhiPixelFormat : std::uint8_t {
    kRgba8Unorm = 0, ///< matches crisp::ui::CtPixelFormat::kRgba8888
    kR8Unorm = 1,    ///< glyph atlas coverage
    kRgba8UnormSrgb = 2, ///< explicitly encoded sRGB byte target
};

/// Convert one linear 8-bit channel to sRGB encoding with half-up rounding.
std::uint8_t linearToSrgb8(std::uint8_t linear) noexcept;

/// Convert one sRGB-encoded 8-bit channel back to linear with half-up rounding.
std::uint8_t srgbToLinear8(std::uint8_t srgb) noexcept;

/// Encode a premultiplied RGBA word for an sRGB target. Alpha is preserved;
/// RGB is un-premultiplied, encoded, then re-premultiplied.
std::uint32_t encodePremultiplied(std::uint32_t rgba) noexcept;

struct CtRhiTextureDesc {
    int width = 0;
    int height = 0;
    CtRhiPixelFormat format = CtRhiPixelFormat::kRgba8Unorm;
    bool renderTarget = false;
};

struct CtRhiBufferDesc {
    std::size_t sizeBytes = 0;
    bool dynamic = false;
};

/// Premultiplied alpha is the ONLY blend mode (section 4.2).
enum class CtRhiBlend : std::uint8_t {
    kNone = 0,
    kPremultipliedAlpha = 1,
};

struct CtRhiPipelineDesc {
    CtRhiPixelFormat colorFormat = CtRhiPixelFormat::kRgba8Unorm;
    CtRhiBlend blend = CtRhiBlend::kPremultipliedAlpha;
    bool sampleTexture = false; ///< false = solid path, true = glyph path
    bool scissorEnabled = true;
};

/// THE only vertex format. Colors are ALREADY premultiplied.
/// 4 floats (16 B) + 1 packed RGBA word (4 B) = 20 B, 4-byte aligned.
struct CtRhiVertex {
    float x = 0, y = 0;     ///< device pixels
    float u = 0, v = 0;     ///< normalized UV (0 for the solid path)
    std::uint32_t rgba = 0; ///< packed R | G<<8 | B<<16 | A<<24, PREMULT.
};

static_assert(sizeof(CtRhiVertex) == 20, "vertex layout must stay packed");
static_assert(alignof(CtRhiVertex) == 4, "no hidden padding");

/// Per-segment vertex capacity. Independent of the UI command-buffer size:
/// one drawText emits 6 vertices PER GLYPH (section 7.2).
inline constexpr std::uint32_t kMaxVertices = 65536;
inline constexpr std::size_t kMaxVertexBufferBytes =
    static_cast<std::size_t>(kMaxVertices) * sizeof(CtRhiVertex);

// ---------------------------------------------------------------------------
// Resource handles (owned by the CALLER, created by the device factories)
// ---------------------------------------------------------------------------

class CtRhiTexture {
public:
    virtual ~CtRhiTexture() = default;
    virtual const CtRhiTextureDesc& desc() const noexcept = 0;
};

class CtRhiBuffer {
public:
    virtual ~CtRhiBuffer() = default;
    virtual const CtRhiBufferDesc& desc() const noexcept = 0;
};

class CtRhiPipeline {
public:
    virtual ~CtRhiPipeline() = default;
};

/// One draw call. There is deliberately NO vertex-buffer field: the DEVICE
/// owns one streaming vertex buffer (uploadVertices writes it, draw reads
/// it), so a caller-supplied pointer could only be ignored.
struct CtRhiDrawCmd {
    CtRhiPipeline* pipeline = nullptr;
    std::uint32_t firstVertex = 0;
    std::uint32_t vertexCount = 0;
    const CtRhiTexture* texture = nullptr; ///< nullptr = solid path
    CtRhiRect scissor;                     ///< = flush(damage)
};

/// Identifies one borrowed window target on a device. kPrimarySurfaceId is
/// the legacy alias for the current primary target; kNoSurfaceId selects
/// off-screen mode without unregistering any target (RHI6).
using CtRhiSurfaceId = std::uint32_t;
constexpr CtRhiSurfaceId kPrimarySurfaceId = 0;
constexpr CtRhiSurfaceId kNoSurfaceId = 0xFFFFFFFFu;

/// Off-screen readback view; the storage stays owned by the device.
struct CtRhiReadback {
    const std::uint8_t* pixels = nullptr;
    int width = 0;
    int height = 0;
    CtRhiPixelFormat format = CtRhiPixelFormat::kRgba8Unorm;
    std::size_t bytesPerRow = 0;
};

// ---------------------------------------------------------------------------
// Font identity (a VIEW: building a CtFont per lookup would allocate)
// ---------------------------------------------------------------------------

struct CtFontKey {
    std::uint32_t pixelSize = 14;
    std::u16string_view family;
};

struct CtRhiTextMetrics {
    int width = 0;
    int height = 0;
};

// ---------------------------------------------------------------------------
// The device
// ---------------------------------------------------------------------------

/// Hardware-API-agnostic render device. Locked to its creating thread; every
/// method asserts that affinity (debug abort / release degrades).
class CtRenderDevice {
public:
    virtual ~CtRenderDevice() = default;

    virtual CtRhiApi api() const noexcept = 0;
    virtual bool supports(CtRhiFeature f) const noexcept = 0;

    // --- surface / target -------------------------------------------------
    virtual CtRhiError attachSurface(const CtRhiSurfaceHandle& h) noexcept = 0;
    virtual void detachSurface() noexcept = 0;

    /// RHI6: register a borrowed native window and return its real id.
    /// The default implementation supports only the legacy primary target.
    /// On failure outId is set to kNoSurfaceId.
    virtual CtRhiError registerSurface(const CtRhiSurfaceHandle& h,
                                       CtRhiSurfaceId& outId) noexcept;

    /// RHI6: release one registered target. kPrimarySurfaceId resolves to the
    /// current primary. The default implementation handles only the primary.
    virtual CtRhiError unregisterSurface(CtRhiSurfaceId id) noexcept;

    /// RHI6: select the target used by blit()/present(). kNoSurfaceId selects
    /// off-screen mode without releasing registered targets.
    virtual CtRhiError selectSurface(CtRhiSurfaceId id) noexcept;

    /// RHI6: id of the current target for trace records. The default legacy
    /// implementation reports kNoSurfaceId; concrete backends map the primary
    /// target to kPrimarySurfaceId.
    virtual CtRhiSurfaceId activeSurface() const noexcept;

    /// Recreates the swap chain (window) or the off-screen target.
    virtual CtRhiError resizeTarget(int w, int h) noexcept = 0;

    // --- resources (CALLER owns the result; failure => nullptr + err) -----
    virtual std::unique_ptr<CtRhiTexture> createTexture(
        const CtRhiTextureDesc& d, CtRhiError& err) noexcept = 0;
    virtual std::unique_ptr<CtRhiBuffer> createBuffer(
        const CtRhiBufferDesc& d, CtRhiError& err) noexcept = 0;
    virtual std::unique_ptr<CtRhiPipeline> createPipeline(
        const CtRhiPipelineDesc& d, CtRhiError& err) noexcept = 0;

    // --- frame ------------------------------------------------------------
    /// Start a frame rendering into `colorTarget` (null = the backbuffer).
    virtual CtRhiError beginFrame(CtRhiTexture* colorTarget) noexcept = 0;

    /// Write ONE segment into the device's streaming vertex buffer with
    /// DISCARD semantics. The buffer is created by the device ONCE in its
    /// init() ({kMaxVertexBufferBytes, dynamic = true}) and is never exposed
    /// to the caller; beginFrame never recreates it.
    virtual CtRhiError uploadVertices(const CtRhiVertex* verts,
                                      std::uint32_t count) noexcept = 0;

    /// Upload a texture sub-rect (glyph atlas patches).
    virtual CtRhiError uploadTexture(CtRhiTexture& tex, const CtRhiRect& region,
                                     const void* pixels,
                                     std::size_t bytesPerRow) noexcept = 0;

    virtual void draw(const CtRhiDrawCmd* cmds, std::size_t count) noexcept = 0;
    virtual CtRhiError endFrame() noexcept = 0;

    /// Copy the WHOLE color target to the swap-chain backbuffer. `dirtyHint`
    /// is advisory (informs the compositor where possible); it never limits
    /// the copy.
    virtual CtRhiError blitColorTargetToBackbuffer(
        const CtRhiRect& dirtyHint) noexcept = 0;

    /// THE single present point.
    virtual CtRhiError present() noexcept = 0;

    /// Off-screen backends: copy the color target.
    virtual CtRhiError readRenderTarget(CtRhiReadback& out) noexcept = 0;
};

/// Factory. On failure returns nullptr and sets `err`; no exception crosses
/// this boundary (allocation failure is reported the same way).
std::unique_ptr<CtRenderDevice> createRenderDevice(
    const CtRhiDeviceDesc& desc, CtRhiError& err) noexcept;

} // namespace crisp::rhi
