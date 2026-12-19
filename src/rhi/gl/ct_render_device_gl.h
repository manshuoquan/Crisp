#pragma once

// ct_render_device_gl.h - OpenGL >=3.3 core device (RHI4 + RHI5).
// Off-screen by default: the color target is the image, blit/present are
// successful no-ops. RHI5 extends it with OPTIONAL window presentation:
// attachSurface(borrowed native handle) switches the core context's drawable
// through CtGlPlatform (doc 13). Pixel-format compatibility is platform-owned;
// unsupported formats return kSwapChainFailure.
//
// INVARIANT I1: at most ONE live GL device per thread. A second create() on
// the same thread returns nullptr + kResourceLimit (doc section 3.4b).
//
// MEMBER ORDER (doc section 3.5): m_ctx is declared BEFORE m_impl so that it
// is destroyed AFTER it - the context must outlive the GL objects that
// ~CtRenderDeviceGl deletes while it is still current.

#ifdef CRISP_RHI_OPENGL

#include <cstddef>
#include <cstdint>
#include <memory>

#include "ct_render_device.h"
#include "event/ct_thread_affinity.h"
#include "gl/ct_gl_api.h"
#include "gl/ct_gl_context.h"

namespace crisp::rhi {

class CtGlTexture;
class CtGlBuffer;
class CtGlPipeline;

/// OpenGL 3.3 core off-screen implementation of CtRenderDevice (RHI4).
class CtRenderDeviceGl final : public CtRenderDevice {
public:
    /// Bootstrap steps 1-9 (doc section 3.2). Failure -> nullptr + `err`, no
    /// platform context or drawable left behind. I1: kResourceLimit on a
    /// second device. nativeDisplay is forwarded unchanged to
    /// CtGlContext::create(); the 2-argument form stays source-compatible.
    static std::unique_ptr<CtRenderDeviceGl> create(
        const CtRhiDeviceDesc& desc, CtRhiError& err,
        void* nativeDisplay = nullptr) noexcept;

    /// Doc section 3.5 steps 1-3; each a NO-OP when its state is absent, so
    /// an empty shell (no impl / invalid context) is safe to destroy.
    ~CtRenderDeviceGl() override;

    CtRenderDeviceGl(const CtRenderDeviceGl&) = delete;
    CtRenderDeviceGl& operator=(const CtRenderDeviceGl&) = delete;

    // --- CtRenderDevice ---
    CtRhiApi api() const noexcept override { return CtRhiApi::kOpenGL; }
    bool supports(CtRhiFeature f) const noexcept override;

    CtRhiError attachSurface(const CtRhiSurfaceHandle& h) noexcept override;
    void detachSurface() noexcept override;
    CtRhiError registerSurface(const CtRhiSurfaceHandle& h,
                               CtRhiSurfaceId& outId) noexcept override;
    CtRhiError unregisterSurface(CtRhiSurfaceId id) noexcept override;
    CtRhiError selectSurface(CtRhiSurfaceId id) noexcept override;
    CtRhiSurfaceId activeSurface() const noexcept override;
    CtRhiError resizeTarget(int w, int h) noexcept override;

    std::unique_ptr<CtRhiTexture> createTexture(const CtRhiTextureDesc& d,
                                                CtRhiError& err) noexcept override;
    std::unique_ptr<CtRhiBuffer> createBuffer(const CtRhiBufferDesc& d,
                                              CtRhiError& err) noexcept override;
    std::unique_ptr<CtRhiPipeline> createPipeline(const CtRhiPipelineDesc& d,
                                                  CtRhiError& err) noexcept override;

    CtRhiError beginFrame(CtRhiTexture* colorTarget) noexcept override;
    CtRhiError uploadVertices(const CtRhiVertex* verts,
                              std::uint32_t count) noexcept override;
    CtRhiError uploadTexture(CtRhiTexture& tex, const CtRhiRect& region,
                             const void* pixels,
                             std::size_t bytesPerRow) noexcept override;
    void draw(const CtRhiDrawCmd* cmds, std::size_t count) noexcept override;
    CtRhiError endFrame() noexcept override;
    CtRhiError blitColorTargetToBackbuffer(
        const CtRhiRect& dirtyHint) noexcept override;
    CtRhiError present() noexcept override;
    CtRhiError readRenderTarget(CtRhiReadback& out) noexcept override;

    // --- diagnostics (NOT part of CtRenderDevice) ---
    bool valid() const noexcept;                       ///< context + programs live
    unsigned lastGlErrorForTest() const noexcept;      ///< raw GL enum, 0 = none
    const char* versionStringForTest() const noexcept; ///< GL_VERSION string

    /// RHI5 test hook (doc 13 section 7): read the DEFAULT framebuffer after
    /// a present blit, returning the screen-top and screen-bottom rows. Only
    /// meaningful while a window is attached. `top`/`bottom` are RGBA8 (4 B).
    bool readDefaultFramebufferForTest(std::uint8_t top[4],
                                       std::uint8_t bottom[4],
                                       int w, int h) noexcept;

    /// Number of live GL devices owned by THIS thread (I1). Public because
    /// tests assert it after rollback (case 23) and a second create (24).
    static int liveDeviceCountForTest() noexcept;

    /// RHI6 test hooks: count successful uploads and live target records.
    std::uint64_t uploadVerticesCallCountForTest() const noexcept;
    std::size_t registeredSurfaceCountForTest() const noexcept;

    /// Format of the color target used by the most recent beginFrame.
    /// Owner-thread only; a foreign call is refused by the device affinity.
    CtRhiPixelFormat capturedFormatForTest() const noexcept;

private:
    struct Impl;       ///< keeps GL state out of this header
    struct GlSurface; ///< one borrowed window target (RHI6)

    /// Empty shell; create() runs bootstrap in place (CtGlContext is neither
    /// copyable nor movable). `impl` may be null, `m_ctx` may be invalid.
    CtRenderDeviceGl(std::unique_ptr<Impl> impl,
                     std::shared_ptr<bool> alive) noexcept;

    /// Check thread affinity + current context for every public entry.
    bool enter() noexcept;

    /// Bootstrap step 9: version/size self-check, built-in programs and
    /// uniform locations. Static so it can access the private Impl.
    static bool finishBootstrap(Impl& impl, const CtRhiDeviceDesc& desc,
                                CtRhiError& err) noexcept;
    /// Create the single stream VBO + VAO with fixed attribute layout.
    static bool createStreamObjects(Impl& impl) noexcept;

    // --- RHI5 window present helpers (doc 13) ---
    /// Lazily build the present program + normalized full-screen quad.
    static bool ensurePresentObjects(Impl& impl) noexcept;
    // --- RHI6 multi-target helpers ---
    CtRhiSurfaceId resolveSurfaceId(const Impl& impl,
                                    CtRhiSurfaceId id) const noexcept;
    GlSurface* findSurface(Impl& impl, CtRhiSurfaceId realId) noexcept;
    CtRhiError switchSurfaceDrawable(Impl& impl,
                                     CtRhiSurfaceId realId) noexcept;
    void releaseAllSurfaces(Impl& impl) noexcept;
    void syncActiveMirror(Impl& impl, GlSurface* surface) noexcept;

    crisp::event::CtThreadAffinity m_affinity;
    std::shared_ptr<bool> m_alive;
    gl::CtGlContext m_ctx;      // declared first -> destroyed last
    std::unique_ptr<Impl> m_impl;
    bool m_registered = false;  // only a fully built device registers in TLS
};

} // namespace crisp::rhi

#endif // CRISP_RHI_OPENGL
