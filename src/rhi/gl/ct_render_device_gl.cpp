// ct_render_device_gl.cpp - OpenGL 3.3 core off-screen device (RHI4).
// Implements docs/ui/12-rhi4-opengl-architecture.md sections 3, 5-9.

#include "ct_render_device_gl.h"

#ifdef CRISP_RHI_OPENGL

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <new>
#include <vector>

#include "ct_gl_loader.h"
#include "ct_gl_resources.h"
#include "ct_gl_shaders.h"

namespace crisp::rhi {
namespace {

using namespace gl;

constexpr CtRhiSurfaceId kMaxRhiSurfaces = 4; ///< doc11 §12 four-window budget

/// Invariant I1: one live GL device per thread (a TLS slot, zero-cost).
thread_local int s_liveDeviceCount = 0;

CtRhiError mapGlError(GLenum e) noexcept {
    switch (e) {
    case kGlNoError: return CtRhiError::kOk;
    case kGlOutOfMemory: return CtRhiError::kOutOfDeviceMemory;
    case kGlInvalidOperation: return CtRhiError::kNotInitialized;
    case kGlInvalidValue:
    case kGlInvalidEnum:
    case kGlInvalidFramebufferOperation: return CtRhiError::kResourceLimit;
    default: return CtRhiError::kResourceLimit;
    }
}

/// Parse "major.minor..." without prefix comparison (doc case 1).
bool versionAtLeast33(const char* v) noexcept {
    if (v == nullptr)
        return false;
    int major = 0;
    int minor = 0;
    if (std::sscanf(v, "%d.%d", &major, &minor) < 2)
        return false;
    return major > 3 || (major == 3 && minor >= 3);
}

/// Compile one shader; on failure logs to bootDiag and returns 0.
GLuint compileShader(const CtGlApi& api, GLenum type,
                     const char* source) noexcept {
    const GLuint shader = api.glCreateShader(type);
    if (shader == 0)
        return 0;
    api.glShaderSource(shader, 1, &source, nullptr);
    api.glCompileShader(shader);
    GLint ok = 0;
    api.glGetShaderiv(shader, kGlCompileStatus, &ok);
    if (ok == 0) {
        GLint len = 0;
        api.glGetShaderiv(shader, kGlInfoLogLength, &len);
        char buf[1024] = {};
        if (len > 1)
            api.glGetShaderInfoLog(shader,
                                   static_cast<GLsizei>(std::min<int>(len - 1, 1023)),
                                   nullptr, buf);
        bootDiagSetShaderLog(buf);
        api.glDeleteShader(shader);
        return 0;
    }
    return shader;
}

/// Link a program from two shaders; shaders are deleted after linking.
GLuint buildProgram(const CtGlApi& api, const char* vs, const char* fs) noexcept {
    const GLuint v = compileShader(api, kGlVertexShader, vs);
    if (v == 0)
        return 0;
    const GLuint f = compileShader(api, kGlFragmentShader, fs);
    if (f == 0) {
        api.glDeleteShader(v);
        return 0;
    }
    const GLuint program = api.glCreateProgram();
    if (program != 0) {
        api.glAttachShader(program, v);
        api.glAttachShader(program, f);
        api.glLinkProgram(program);
        GLint ok = 0;
        api.glGetProgramiv(program, kGlLinkStatus, &ok);
        if (ok == 0) {
            GLint len = 0;
            api.glGetProgramiv(program, kGlInfoLogLength, &len);
            char buf[1024] = {};
            if (len > 1)
                api.glGetProgramInfoLog(
                    program, static_cast<GLsizei>(std::min<int>(len - 1, 1023)),
                    nullptr, buf);
            bootDiagSetShaderLog(buf);
            api.glDeleteProgram(program);
            api.glDeleteShader(v);
            api.glDeleteShader(f);
            return 0;
        }
    }
    api.glDeleteShader(v);
    api.glDeleteShader(f);
    return program;
}

void setupStateBaseline(const CtGlApi& api) noexcept {
    api.glDisable(kGlDither);
    api.glDisable(kGlMultisample);
    api.glDisable(kGlFramebufferSrgb);
    api.glDisable(kGlCullFace);
    api.glDisable(kGlDepthTest);
    api.glDisable(kGlStencilTest);
    api.glDisable(kGlColorLogicOp);
    api.glDisable(kGlSampleAlphaToCoverage);
    api.glDisable(kGlRasterizerDiscard);
    api.glEnable(kGlScissorTest);
    api.glEnable(kGlBlend);
    api.glBlendFunc(kGlOne, kGlOneMinusSrcAlpha);
    api.glPixelStorei(kGlUnpackAlignment, 1);
    api.glPixelStorei(kGlPackAlignment, 1);
}

} // namespace

/// One borrowed window target. The HWND stays owned by the caller; the
/// device owns the HDC and releases it on unregister/destruction.
struct CtRenderDeviceGl::GlSurface {
    CtRhiSurfaceId id = kNoSurfaceId;
    HWND hwnd = nullptr;
    HDC dc = nullptr;
    int pixelFormat = 0;
    int swapW = 0;
    int swapH = 0;
};

/// Holds all GL state. Its destructor frees MEMORY ONLY (never calls GL).
struct CtRenderDeviceGl::Impl {
    CtGlApi api;
    GLuint programSolid = 0;
    GLuint programTextured = 0;
    GLint viewportLocSolid = -1;
    GLint viewportLocTextured = -1;
    GLint atlasLoc = -1;
    GLuint vao = 0;
    GLuint vbo = 0;
    GLuint fbo = 0;
    GLint maxTextureSize = 0;
    int width = 0;
    int height = 0;
    bool inFrame = false;
    bool debugLayer = false;
    /// RHI7: format of the color target used by the last beginFrame. Storage
    /// stays GL_RGBA8; encoding is done on the CPU before glBufferSubData.
    CtRhiPixelFormat targetFormat = CtRhiPixelFormat::kRgba8Unorm;
    CtRhiTexture* lastTarget = nullptr; ///< borrowed from the last beginFrame
    std::unique_ptr<std::uint8_t[]> readback;
    std::size_t readbackCapacity = 0;
    GLenum lastGlError = kGlNoError;
    char version[128] = {};

    // --- RHI5 window present (doc 13) -------------------------------------
    HWND presentHwnd = nullptr;      ///< BORROWED window (nullptr = off-screen)
    HDC presentDc = nullptr;         ///< GetDC(presentHwnd); RHI owns this DC
    int presentPixelFormat = 0;      ///< format index applied on the target DC;
                                     ///< retained per spec §4.1 for diagnostics
    GLuint presentProgram = 0;
    GLint presentTexLoc = -1;
    GLuint presentVao = 0;
    GLuint presentVbo = 0;
    int swapW = 0;
    int swapH = 0;

    // --- RHI6 multi-target state -----------------------------------------
    std::vector<GlSurface> surfaces;
    CtRhiSurfaceId activeRealId = kNoSurfaceId;
    CtRhiSurfaceId primaryRealId = kNoSurfaceId;
    CtRhiSurfaceId nextRealId = 1;
    std::uint64_t uploadCount = 0;

    /// Idempotent GL-name deletion; only called while core is current.
    void destroyGlObjects() noexcept {
        if (programSolid != 0) { api.glDeleteProgram(programSolid); programSolid = 0; }
        if (programTextured != 0) { api.glDeleteProgram(programTextured); programTextured = 0; }
        if (presentProgram != 0) { api.glDeleteProgram(presentProgram); presentProgram = 0; }
        if (fbo != 0) { api.glDeleteFramebuffers(1, &fbo); fbo = 0; }
        if (vao != 0) { api.glDeleteVertexArrays(1, &vao); vao = 0; }
        if (vbo != 0) { api.glDeleteBuffers(1, &vbo); vbo = 0; }
        if (presentVao != 0) { api.glDeleteVertexArrays(1, &presentVao); presentVao = 0; }
        if (presentVbo != 0) { api.glDeleteBuffers(1, &presentVbo); presentVbo = 0; }
    }

    /// Poll glGetError once and record the raw code. GL clears its flag on
    /// each call, so one poll drains one error.
    CtRhiError pollGlError() noexcept {
        lastGlError = api.glGetError();
        return mapGlError(lastGlError);
    }

    /// Per-entry check (doc section 9.1): ONLY in debug mode does it poll
    /// glGetError after a hot-path entry. The default mode must NOT poll here
    /// - glGetError is a sync point and the flag is drained by endFrame.
    CtRhiError checkEntry() noexcept {
        if (!debugLayer)
            return CtRhiError::kOk;
        const CtRhiError e = pollGlError();
        return e;
    }
};

CtRenderDeviceGl::CtRenderDeviceGl(std::unique_ptr<Impl> impl,
                                   std::shared_ptr<bool> alive) noexcept
    : m_alive(std::move(alive)), m_impl(std::move(impl)) {}

CtRenderDeviceGl::~CtRenderDeviceGl() {
    // Doc section 3.5 steps 1-3; all no-ops on an empty shell.
    if (m_impl) {
        // RHI5/RHI6: switch current back to the helper DC and release every
        // borrowed window DC BEFORE deleting GL names.
        if (!m_impl->surfaces.empty())
            releaseAllSurfaces(*m_impl);
        if (m_ctx.isCurrent() || m_ctx.ensureCurrent())
            m_impl->destroyGlObjects();
        if (m_alive)
            *m_alive = false; // announce to resources before context teardown
    }
    if (m_registered) {
        --s_liveDeviceCount;
        m_registered = false;
    }
    // Steps 4-5 are performed by ~CtGlContext (member, declared before m_impl).
}

/// Bootstrap step 9: version/size self-check, built-in programs and uniforms.
bool CtRenderDeviceGl::finishBootstrap(Impl& impl,
                                       const CtRhiDeviceDesc& desc,
                                       CtRhiError& err) noexcept {
    const char* version = reinterpret_cast<const char*>(
        impl.api.glGetString(kGlVersion));
    if (version != nullptr) {
        std::strncpy(impl.version, version, sizeof(impl.version) - 1);
        impl.version[sizeof(impl.version) - 1] = '\0';
    }
    if (!versionAtLeast33(impl.version)) {
        err = CtRhiError::kDeviceCreationFailed;
        return false;
    }

    impl.api.glGetIntegerv(kGlMaxTextureSize, &impl.maxTextureSize);
    const int need = std::max(512, std::max(desc.surfaceSize.width,
                                            desc.surfaceSize.height));
    if (impl.maxTextureSize < need) {
        err = CtRhiError::kDeviceCreationFailed; // case 23 injection point
        return false;
    }

    impl.programSolid = buildProgram(impl.api, kSolidVertexShader,
                                     kSolidFragmentShader);
    impl.programTextured = buildProgram(impl.api, kTexturedVertexShader,
                                        kTexturedFragmentShader);
    if (impl.programSolid == 0 || impl.programTextured == 0) {
        err = CtRhiError::kDeviceCreationFailed;
        return false;
    }
    impl.viewportLocSolid = impl.api.glGetUniformLocation(impl.programSolid,
                                                          "viewportSize");
    impl.viewportLocTextured = impl.api.glGetUniformLocation(
        impl.programTextured, "viewportSize");
    impl.atlasLoc = impl.api.glGetUniformLocation(impl.programTextured, "atlas");
    impl.api.glUseProgram(impl.programTextured);
    impl.api.glUniform1i(impl.atlasLoc, 0); // sampler unit 0 (doc 6.3)
    return true;
}

/// Create the single stream VBO + VAO with fixed attribute layout (doc 8.2).
bool CtRenderDeviceGl::createStreamObjects(Impl& impl) noexcept {
    const CtGlApi& api = impl.api;
    api.glGenVertexArrays(1, &impl.vao);
    api.glGenBuffers(1, &impl.vbo);
    api.glGenFramebuffers(1, &impl.fbo); // single FBO, attached per frame
    if (impl.vao == 0 || impl.vbo == 0 || impl.fbo == 0)
        return false;

    api.glBindVertexArray(impl.vao);
    api.glBindBuffer(kGlArrayBuffer, impl.vbo);
    api.glBufferData(kGlArrayBuffer, kMaxVertexBufferBytes, nullptr,
                     kGlStreamDraw);
    constexpr std::size_t stride = sizeof(CtRhiVertex);
    // loc 0: position (2 floats @ 0); loc 1: uv (@ 8); loc 2: packed color
    // (4 unsigned bytes, normalized, @ 16).
    api.glVertexAttribPointer(0, 2, kGlFloat, kGlFalse,
                              static_cast<GLsizei>(stride),
                              reinterpret_cast<const void*>(0));
    api.glVertexAttribPointer(1, 2, kGlFloat, kGlFalse,
                              static_cast<GLsizei>(stride),
                              reinterpret_cast<const void*>(8));
    api.glVertexAttribPointer(2, 4, kGlUnsignedByte, kGlTrue,
                              static_cast<GLsizei>(stride),
                              reinterpret_cast<const void*>(16));
    api.glEnableVertexAttribArray(0);
    api.glEnableVertexAttribArray(1);
    api.glEnableVertexAttribArray(2);
    api.glBindVertexArray(0);
    return true;
}

bool CtRenderDeviceGl::ensurePresentObjects(Impl& impl) noexcept {
    // ALL three object kinds must exist: a previous partial build (e.g. VAO
    // creation failed) must retry rather than early-return (audit WARN).
    if (impl.presentProgram != 0 && impl.presentVao != 0 &&
        impl.presentVbo != 0)
        return true; // already built (detach keeps them for zero realloc)
    const CtGlApi& api = impl.api;
    impl.presentProgram = buildProgram(api, kPresentVertexShader,
                                       kPresentFragmentShader);
    if (impl.presentProgram == 0)
        return false;
    impl.presentTexLoc = api.glGetUniformLocation(impl.presentProgram, "src");

    // Normalized full-screen quad: positions 0..1, matching UV 0..1.
    // stride = 2 floats pos + 2 floats uv = 16 bytes.
    struct Vertex { GLfloat pos[2]; GLfloat uv[2]; };
    const Vertex quad[6] = {
        {{0.f, 0.f}, {0.f, 0.f}}, {{1.f, 0.f}, {1.f, 0.f}},
        {{1.f, 1.f}, {1.f, 1.f}}, {{0.f, 0.f}, {0.f, 0.f}},
        {{1.f, 1.f}, {1.f, 1.f}}, {{0.f, 1.f}, {0.f, 1.f}},
    };
    api.glGenVertexArrays(1, &impl.presentVao);
    api.glGenBuffers(1, &impl.presentVbo);
    if (impl.presentVao == 0 || impl.presentVbo == 0) {
        // Roll back the partial build so a retry starts clean (audit WARN).
        if (impl.presentVao != 0) { api.glDeleteVertexArrays(1, &impl.presentVao); impl.presentVao = 0; }
        if (impl.presentVbo != 0) { api.glDeleteBuffers(1, &impl.presentVbo); impl.presentVbo = 0; }
        api.glDeleteProgram(impl.presentProgram);
        impl.presentProgram = 0;
        impl.presentTexLoc = -1;
        return false;
    }
    api.glBindVertexArray(impl.presentVao);
    api.glBindBuffer(kGlArrayBuffer, impl.presentVbo);
    api.glBufferData(kGlArrayBuffer, sizeof(quad), quad, kGlStaticDraw);
    api.glVertexAttribPointer(0, 2, kGlFloat, kGlFalse, sizeof(Vertex),
                              reinterpret_cast<const void*>(0));
    api.glVertexAttribPointer(1, 2, kGlFloat, kGlFalse, sizeof(Vertex),
                              reinterpret_cast<const void*>(8));
    api.glEnableVertexAttribArray(0);
    api.glEnableVertexAttribArray(1);
    api.glBindVertexArray(0);

    // Sampler MUST be unit 0 (doc 12 section 6.3); no viewport uniform.
    api.glUseProgram(impl.presentProgram);
    api.glActiveTexture(kGlTexture0);
    api.glUniform1i(impl.presentTexLoc, 0);
    return true;
}

CtRhiSurfaceId CtRenderDeviceGl::resolveSurfaceId(
    const Impl& impl, CtRhiSurfaceId id) const noexcept {
    if (id == kPrimarySurfaceId)
        return impl.primaryRealId;
    if (id == kNoSurfaceId)
        return kNoSurfaceId;
    return id;
}

CtRenderDeviceGl::GlSurface* CtRenderDeviceGl::findSurface(
    Impl& impl, CtRhiSurfaceId realId) noexcept {
    if (realId == kNoSurfaceId)
        return nullptr;
    for (GlSurface& s : impl.surfaces)
        if (s.id == realId)
            return &s;
    return nullptr;
}

void CtRenderDeviceGl::syncActiveMirror(Impl& impl, GlSurface* surface) noexcept {
    if (surface == nullptr) {
        impl.presentHwnd = nullptr;
        impl.presentDc = nullptr;
        impl.presentPixelFormat = 0;
        impl.swapW = 0;
        impl.swapH = 0;
        return;
    }
    impl.presentHwnd = surface->hwnd;
    impl.presentDc = surface->dc;
    impl.presentPixelFormat = surface->pixelFormat;
    impl.swapW = surface->swapW;
    impl.swapH = surface->swapH;
}

CtRhiError CtRenderDeviceGl::switchSurfaceDrawable(
    Impl& impl, CtRhiSurfaceId realId, HDC rollbackDc) noexcept {
    GlSurface* surface = findSurface(impl, realId);
    if (surface == nullptr || surface->dc == nullptr)
        return CtRhiError::kSurfaceNotAttached;
    if (!IsWindow(surface->hwnd))
        return CtRhiError::kSwapChainFailure;
    if (wglMakeCurrent(surface->dc, m_ctx.coreContext()) == FALSE) {
        wglMakeCurrent(rollbackDc, m_ctx.coreContext());
        return CtRhiError::kSwapChainFailure;
    }
    impl.activeRealId = realId;
    syncActiveMirror(impl, surface);
    return CtRhiError::kOk;
}

void CtRenderDeviceGl::releaseAllSurfaces(Impl& impl) noexcept {
    if (!impl.surfaces.empty())
        wglMakeCurrent(m_ctx.dc(), m_ctx.coreContext());
    for (GlSurface& s : impl.surfaces) {
        if (s.dc != nullptr && s.hwnd != nullptr && IsWindow(s.hwnd))
            ReleaseDC(s.hwnd, s.dc);
    }
    impl.surfaces.clear();
    impl.activeRealId = kNoSurfaceId;
    impl.primaryRealId = kNoSurfaceId;
    syncActiveMirror(impl, nullptr);
}

std::unique_ptr<CtRenderDeviceGl> CtRenderDeviceGl::create(
    const CtRhiDeviceDesc& desc, CtRhiError& err) noexcept {
    err = CtRhiError::kOk;
    if (desc.surfaceSize.width <= 0 || desc.surfaceSize.height <= 0) {
        err = CtRhiError::kTargetSizeInvalid;
        return nullptr;
    }
    if (s_liveDeviceCount > 0) { // invariant I1
        err = CtRhiError::kResourceLimit;
        return nullptr;
    }
    bootDiagClear();

    std::shared_ptr<bool> alive;
    try {
        alive = std::make_shared<bool>(true); // the only allowed catch point
    } catch (...) {
        err = CtRhiError::kOutOfDeviceMemory;
        return nullptr;
    }
    std::unique_ptr<CtRenderDeviceGl> device(
        new (std::nothrow) CtRenderDeviceGl(nullptr, std::move(alive)));
    if (!device) {
        err = CtRhiError::kOutOfDeviceMemory;
        return nullptr;
    }
    device->m_impl.reset(new (std::nothrow) Impl());
    if (!device->m_impl) {
        err = CtRhiError::kOutOfDeviceMemory;
        return nullptr;
    }
    try {
        device->m_impl->surfaces.reserve(kMaxRhiSurfaces); // no alloc on register
    } catch (...) {
        err = CtRhiError::kOutOfDeviceMemory;
        return nullptr;
    }
    device->m_impl->debugLayer = desc.enableDebugLayer;
    device->m_impl->width = desc.surfaceSize.width;
    device->m_impl->height = desc.surfaceSize.height;

    if (!device->m_ctx.create(device->m_impl->api, err))
        return nullptr; // handles rolled back by ~CtGlContext

    HMODULE module = GetModuleHandleW(L"opengl32.dll");
    if (module == nullptr ||
        !glResolve(device->m_impl->api, module)) {
        err = CtRhiError::kDeviceCreationFailed;
        return nullptr;
    }
    if (!finishBootstrap(*device->m_impl, desc, err))
        return nullptr; // GL names rolled back by the empty-shell destructor
    if (!createStreamObjects(*device->m_impl)) {
        err = CtRhiError::kOutOfDeviceMemory;
        return nullptr;
    }
    setupStateBaseline(device->m_impl->api);

    ++s_liveDeviceCount; // register ONLY on the success path
    device->m_registered = true;
    return device;
}

bool CtRenderDeviceGl::enter() noexcept {
    if (!m_affinity.assertSameThread())
        return false;
    if (m_impl == nullptr)
        return false;
    return m_ctx.ensureCurrent();
}

bool CtRenderDeviceGl::supports(CtRhiFeature f) const noexcept {
    switch (f) {
    case CtRhiFeature::kNone:
    case CtRhiFeature::kTextureReadback: return true;
    case CtRhiFeature::kMsaa: return false;
    }
    return false;
}

bool CtRenderDeviceGl::valid() const noexcept {
    return m_ctx.valid() && m_impl && m_impl->programSolid != 0 &&
           m_impl->programTextured != 0 && m_impl->vao != 0 &&
           m_impl->vbo != 0 && m_impl->fbo != 0;
}

unsigned CtRenderDeviceGl::lastGlErrorForTest() const noexcept {
    return m_impl ? static_cast<unsigned>(m_impl->lastGlError) : 0u;
}

const char* CtRenderDeviceGl::versionStringForTest() const noexcept {
    return m_impl ? m_impl->version : "";
}

int CtRenderDeviceGl::liveDeviceCountForTest() noexcept {
    return s_liveDeviceCount;
}

std::uint64_t CtRenderDeviceGl::uploadVerticesCallCountForTest() const noexcept {
    return m_impl ? m_impl->uploadCount : 0u;
}

CtRhiPixelFormat CtRenderDeviceGl::capturedFormatForTest() const noexcept {
    if (!m_affinity.assertSameThread())
        return CtRhiPixelFormat::kRgba8Unorm;
    return m_impl ? m_impl->targetFormat : CtRhiPixelFormat::kRgba8Unorm;
}

std::size_t CtRenderDeviceGl::registeredSurfaceCountForTest() const noexcept {
    return m_impl ? m_impl->surfaces.size() : 0u;
}

CtRhiError CtRenderDeviceGl::registerSurface(const CtRhiSurfaceHandle& h,
                                             CtRhiSurfaceId& outId) noexcept {
    outId = kNoSurfaceId;
    if (!enter())
        return CtRhiError::kNotInitialized;
    if (h.native == nullptr)
        return CtRhiError::kSurfaceNotAttached;
    HWND hwnd = static_cast<HWND>(h.native);
    if (!IsWindow(hwnd))
        return CtRhiError::kSurfaceNotAttached;

    for (const GlSurface& s : m_impl->surfaces) {
        if (s.hwnd == hwnd) {
            outId = s.id;
            return CtRhiError::kOk;
        }
    }
    if (m_impl->surfaces.size() >= kMaxRhiSurfaces)
        return CtRhiError::kResourceLimit;

    RECT rc{};
    if (!GetClientRect(hwnd, &rc))
        return CtRhiError::kTargetSizeInvalid;
    const int clientW = rc.right - rc.left;
    const int clientH = rc.bottom - rc.top;
    if (clientW <= 0 || clientH <= 0)
        return CtRhiError::kTargetSizeInvalid;

    if (!ensurePresentObjects(*m_impl))
        return CtRhiError::kDeviceCreationFailed;

    HDC dc = GetDC(hwnd);
    if (dc == nullptr)
        return CtRhiError::kSwapChainFailure;
    const int targetFormat = GetPixelFormat(dc);
    const int helperFormat = GetPixelFormat(m_ctx.dc());
    if (targetFormat == 0) {
        PIXELFORMATDESCRIPTOR pfd{};
        if (helperFormat == 0 ||
            DescribePixelFormat(m_ctx.dc(), helperFormat, sizeof(pfd), &pfd) == 0 ||
            SetPixelFormat(dc, helperFormat, &pfd) == FALSE) {
            ReleaseDC(hwnd, dc);
            return CtRhiError::kSwapChainFailure;
        }
    } else if (targetFormat != helperFormat) {
        ReleaseDC(hwnd, dc);
        return CtRhiError::kSwapChainFailure;
    }

    if (m_impl->nextRealId >= kNoSurfaceId)
        return CtRhiError::kResourceLimit;
    GlSurface surface;
    surface.id = m_impl->nextRealId++;
    surface.hwnd = hwnd;
    surface.dc = dc;
    surface.pixelFormat = (targetFormat != 0) ? targetFormat : helperFormat;
    surface.swapW = clientW;
    surface.swapH = clientH;
    m_impl->surfaces.push_back(surface);
    if (m_impl->primaryRealId == kNoSurfaceId)
        m_impl->primaryRealId = surface.id;
    outId = surface.id;
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceGl::selectSurface(CtRhiSurfaceId id) noexcept {
    if (!enter())
        return CtRhiError::kNotInitialized;
    if (id == kNoSurfaceId) {
        if (m_impl->activeRealId == kNoSurfaceId)
            return CtRhiError::kOk;
        if (wglMakeCurrent(m_ctx.dc(), m_ctx.coreContext()) == FALSE)
            return CtRhiError::kSwapChainFailure;
        m_impl->activeRealId = kNoSurfaceId;
        syncActiveMirror(*m_impl, nullptr);
        return CtRhiError::kOk;
    }

    const CtRhiSurfaceId realId = resolveSurfaceId(*m_impl, id);
    if (realId == kNoSurfaceId)
        return CtRhiError::kSurfaceNotAttached;
    HDC rollbackDc = m_ctx.dc();
    if (GlSurface* active = findSurface(*m_impl, m_impl->activeRealId))
        rollbackDc = active->dc;
    return switchSurfaceDrawable(*m_impl, realId, rollbackDc);
}

CtRhiSurfaceId CtRenderDeviceGl::activeSurface() const noexcept {
    if (m_impl == nullptr || m_impl->activeRealId == kNoSurfaceId)
        return kNoSurfaceId;
    if (m_impl->activeRealId == m_impl->primaryRealId)
        return kPrimarySurfaceId;
    return m_impl->activeRealId;
}

CtRhiError CtRenderDeviceGl::unregisterSurface(CtRhiSurfaceId id) noexcept {
    if (!enter())
        return CtRhiError::kNotInitialized;
    const CtRhiSurfaceId realId = resolveSurfaceId(*m_impl, id);
    if (realId == kNoSurfaceId || findSurface(*m_impl, realId) == nullptr)
        return CtRhiError::kSurfaceNotAttached;
    if (m_impl->activeRealId == realId) {
        const CtRhiError err = selectSurface(kNoSurfaceId);
        if (err != CtRhiError::kOk)
            return err;
    }
    auto& surfaces = m_impl->surfaces;
    for (auto it = surfaces.begin(); it != surfaces.end(); ++it) {
        if (it->id != realId)
            continue;
        if (it->dc != nullptr && it->hwnd != nullptr && IsWindow(it->hwnd))
            ReleaseDC(it->hwnd, it->dc);
        surfaces.erase(it);
        break;
    }
    if (m_impl->primaryRealId == realId)
        m_impl->primaryRealId = kNoSurfaceId;
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceGl::attachSurface(const CtRhiSurfaceHandle& h) noexcept {
    const CtRhiSurfaceId oldPrimary = m_impl->primaryRealId;
    const std::size_t countBefore = m_impl->surfaces.size();
    CtRhiSurfaceId id = kNoSurfaceId;
    CtRhiError err = registerSurface(h, id);
    if (err != CtRhiError::kOk)
        return err;
    err = selectSurface(id);
    if (err != CtRhiError::kOk) {
        if (m_impl->surfaces.size() > countBefore)
            (void)unregisterSurface(id);
        return err;
    }
    m_impl->primaryRealId = id;
    if (oldPrimary != kNoSurfaceId && oldPrimary != id)
        (void)unregisterSurface(oldPrimary);
    return CtRhiError::kOk;
}

void CtRenderDeviceGl::detachSurface() noexcept {
    const CtRhiSurfaceId primary = resolveSurfaceId(*m_impl, kPrimarySurfaceId);
    (void)selectSurface(kNoSurfaceId);
    if (primary != kNoSurfaceId)
        (void)unregisterSurface(primary);
}

CtRhiError CtRenderDeviceGl::resizeTarget(int w, int h) noexcept {
    if (!enter())
        return CtRhiError::kNotInitialized;
    if (m_impl->presentHwnd != nullptr) {
        // Client area is authoritative (doc 13 section 5.4): ignore w/h.
        RECT rc{};
        if (!GetClientRect(m_impl->presentHwnd, &rc))
            return CtRhiError::kTargetSizeInvalid;
        m_impl->swapW = rc.right - rc.left;
        m_impl->swapH = rc.bottom - rc.top;
        if (m_impl->swapW <= 0 || m_impl->swapH <= 0)
            return CtRhiError::kTargetSizeInvalid;
        if (GlSurface* s = findSurface(*m_impl, m_impl->activeRealId)) {
            s->swapW = m_impl->swapW;
            s->swapH = m_impl->swapH;
        }
    } else {
        if (w <= 0 || h <= 0)
            return CtRhiError::kTargetSizeInvalid;
        m_impl->width = w;
        m_impl->height = h;
    }
    m_impl->lastTarget = nullptr;        // borrowed target no longer valid
    // Readback CAPACITY is retained (doc section 15 decision #2).
    return CtRhiError::kOk;
}

std::unique_ptr<CtRhiTexture> CtRenderDeviceGl::createTexture(
    const CtRhiTextureDesc& d, CtRhiError& err) noexcept {
    err = CtRhiError::kOk;
    if (!enter()) {
        err = CtRhiError::kNotInitialized;
        return nullptr;
    }
    if (d.width <= 0 || d.height <= 0) {
        err = CtRhiError::kTargetSizeInvalid;
        return nullptr;
    }
    // RHI7: reject unknown formats before creating any GL object.
    if (d.format != CtRhiPixelFormat::kRgba8Unorm &&
        d.format != CtRhiPixelFormat::kR8Unorm &&
        d.format != CtRhiPixelFormat::kRgba8UnormSrgb) {
        err = CtRhiError::kUnsupportedFormat;
        return nullptr;
    }
    if (d.format == CtRhiPixelFormat::kR8Unorm && d.renderTarget) {
        err = CtRhiError::kUnsupportedFormat; // doc E11
        return nullptr;
    }
    if (std::max(d.width, d.height) > m_impl->maxTextureSize) {
        err = CtRhiError::kResourceLimit;
        return nullptr;
    }

    // RHI7/D6: an sRGB target uses GL_RGBA8 too; encoding is done on the CPU.
    const bool rgba = d.format != CtRhiPixelFormat::kR8Unorm;
    const GLenum internal = rgba ? kGlRgba8 : kGlR8;
    const GLenum format = rgba ? kGlRgba : kGlRed;
    CtGlApi& api = m_impl->api;
    GLuint name = 0;
    api.glGenTextures(1, &name);
    if (name == 0) {
        err = m_impl->pollGlError();
        return nullptr;
    }
    api.glBindTexture(kGlTexture2D, name);
    api.glTexImage2D(kGlTexture2D, 0, static_cast<GLint>(internal), d.width,
                     d.height, 0, format, kGlUnsignedByte, nullptr);
    api.glTexParameteri(kGlTexture2D, kGlTextureMinFilter, kGlNearest);
    api.glTexParameteri(kGlTexture2D, kGlTextureMagFilter, kGlNearest);
    api.glTexParameteri(kGlTexture2D, kGlTextureWrapS, kGlClampToEdge);
    api.glTexParameteri(kGlTexture2D, kGlTextureWrapT, kGlClampToEdge);
    err = m_impl->pollGlError();
    if (err != CtRhiError::kOk) {
        api.glDeleteTextures(1, &name);
        return nullptr;
    }

    std::unique_ptr<CtGlTexture> tex(new (std::nothrow) CtGlTexture(
        d, name, &api, m_alive, &m_ctx, this));
    if (!tex) {
        api.glDeleteTextures(1, &name);
        err = CtRhiError::kOutOfDeviceMemory;
        return nullptr;
    }
    return tex;
}

std::unique_ptr<CtRhiBuffer> CtRenderDeviceGl::createBuffer(
    const CtRhiBufferDesc& d, CtRhiError& err) noexcept {
    err = CtRhiError::kOk;
    if (!enter()) {
        err = CtRhiError::kNotInitialized;
        return nullptr;
    }
    CtGlApi& api = m_impl->api;
    GLuint name = 0;
    api.glGenBuffers(1, &name);
    if (name == 0) {
        err = m_impl->pollGlError();
        return nullptr;
    }
    api.glBindBuffer(kGlArrayBuffer, name);
    api.glBufferData(kGlArrayBuffer,
                     static_cast<GLsizeiptr>(d.sizeBytes), nullptr,
                     d.dynamic ? kGlStreamDraw : kGlStaticDraw);
    err = m_impl->pollGlError();
    if (err != CtRhiError::kOk) {
        api.glDeleteBuffers(1, &name);
        return nullptr;
    }
    std::unique_ptr<CtGlBuffer> buf(new (std::nothrow) CtGlBuffer(
        d, name, &api, m_alive, &m_ctx, this));
    if (!buf) {
        api.glDeleteBuffers(1, &name);
        err = CtRhiError::kOutOfDeviceMemory;
        return nullptr;
    }
    return buf;
}

std::unique_ptr<CtRhiPipeline> CtRenderDeviceGl::createPipeline(
    const CtRhiPipelineDesc& d, CtRhiError& err) noexcept {
    err = CtRhiError::kOk;
    if (!enter()) {
        err = CtRhiError::kNotInitialized;
        return nullptr;
    }
    // RHI7/D6: R8 is atlas-only; an sRGB target is never sampled.
    const bool known = d.colorFormat == CtRhiPixelFormat::kRgba8Unorm ||
                       d.colorFormat == CtRhiPixelFormat::kR8Unorm ||
                       d.colorFormat == CtRhiPixelFormat::kRgba8UnormSrgb;
    const bool r8Solid =
        d.colorFormat == CtRhiPixelFormat::kR8Unorm && !d.sampleTexture;
    const bool srgbSampling =
        d.colorFormat == CtRhiPixelFormat::kRgba8UnormSrgb && d.sampleTexture;
    if (!known || r8Solid || srgbSampling) {
        err = CtRhiError::kUnsupportedFormat; // same rule as D3D11 (doc 5.2)
        return nullptr;
    }
    const GLuint program = d.sampleTexture ? m_impl->programTextured
                                            : m_impl->programSolid;
    std::unique_ptr<CtGlPipeline> p(new (std::nothrow) CtGlPipeline(
        program, d.sampleTexture, d.blend == CtRhiBlend::kPremultipliedAlpha,
        d.scissorEnabled));
    if (!p)
        err = CtRhiError::kOutOfDeviceMemory;
    return p;
}

CtRhiError CtRenderDeviceGl::beginFrame(CtRhiTexture* colorTarget) noexcept {
    if (!enter())
        return CtRhiError::kNotInitialized;
    if (m_impl->inFrame)
        return CtRhiError::kResourceLimit;
    if (colorTarget == nullptr)
        return CtRhiError::kResourceLimit;

    auto* tex = dynamic_cast<CtGlTexture*>(colorTarget);
    if (tex == nullptr)
        return CtRhiError::kUnsupportedFormat; // wrong backend type
    if (tex->owner() != this || !tex->desc().renderTarget)
        return CtRhiError::kResourceLimit;     // wrong device / not a target

    CtGlApi& api = m_impl->api;
    api.glBindFramebuffer(kGlFramebuffer, m_impl->fbo);
    api.glFramebufferTexture2D(kGlFramebuffer, kGlColorAttachment0,
                               kGlTexture2D, tex->name(), 0);
    if (api.glCheckFramebufferStatus(kGlFramebuffer) != kGlFramebufferComplete) {
        api.glBindFramebuffer(kGlFramebuffer, 0);
        return CtRhiError::kResourceLimit;
    }
    api.glViewport(0, 0, tex->desc().width, tex->desc().height);
    // glUniform* targets the CURRENT program; bind each one before writing.
    api.glUseProgram(m_impl->programSolid);
    api.glUniform2f(m_impl->viewportLocSolid,
                    static_cast<GLfloat>(tex->desc().width),
                    static_cast<GLfloat>(tex->desc().height));
    api.glUseProgram(m_impl->programTextured);
    api.glUniform2f(m_impl->viewportLocTextured,
                    static_cast<GLfloat>(tex->desc().width),
                    static_cast<GLfloat>(tex->desc().height));
    api.glBindVertexArray(m_impl->vao);
    m_impl->lastTarget = tex;
    m_impl->targetFormat = tex->desc().format;
    m_impl->inFrame = true;
    return CtRhiError::kOk; // persistent target: never clear
}

CtRhiError CtRenderDeviceGl::uploadVertices(const CtRhiVertex* verts,
                                             std::uint32_t count) noexcept {
    if (!enter())
        return CtRhiError::kNotInitialized;
    if (!m_impl->inFrame)
        return CtRhiError::kNotInitialized;
    if (verts == nullptr || count == 0 || count > kMaxVertices)
        return CtRhiError::kResourceLimit;

    CtGlApi& api = m_impl->api;
    api.glBindBuffer(kGlArrayBuffer, m_impl->vbo);
    api.glBufferData(kGlArrayBuffer, kMaxVertexBufferBytes, nullptr,
                     kGlStreamDraw); // orphaning: GL's WRITE_DISCARD analogue
    if (m_impl->targetFormat != CtRhiPixelFormat::kRgba8UnormSrgb) {
        api.glBufferSubData(kGlArrayBuffer, 0,
                            static_cast<GLsizeiptr>(
                                static_cast<std::size_t>(count) *
                                sizeof(CtRhiVertex)),
                            verts);
    } else {
        // RHI7/D6: encode on the CPU in bounded stack chunks (zero heap
        // allocation). GL_FRAMEBUFFER_SRGB stays disabled in the state
        // baseline, so no driver-side second gamma conversion occurs.
        constexpr std::uint32_t kChunk = 256;
        CtRhiVertex chunk[kChunk];
        std::uint32_t done = 0;
        while (done < count) {
            const std::uint32_t n = std::min(kChunk, count - done);
            std::memcpy(chunk, verts + done,
                        static_cast<std::size_t>(n) * sizeof(CtRhiVertex));
            for (std::uint32_t i = 0; i < n; ++i)
                chunk[i].rgba = encodePremultiplied(chunk[i].rgba);
            api.glBufferSubData(
                kGlArrayBuffer,
                static_cast<GLintptr>(static_cast<std::size_t>(done) *
                                      sizeof(CtRhiVertex)),
                static_cast<GLsizeiptr>(static_cast<std::size_t>(n) *
                                        sizeof(CtRhiVertex)),
                chunk);
            done += n;
        }
    }
    const CtRhiError result = m_impl->checkEntry();
    if (result == CtRhiError::kOk)
        ++m_impl->uploadCount;
    return result;
}

CtRhiError CtRenderDeviceGl::uploadTexture(CtRhiTexture& tex,
                                            const CtRhiRect& region,
                                            const void* pixels,
                                            std::size_t bytesPerRow) noexcept {
    if (!enter())
        return CtRhiError::kNotInitialized;
    auto* glTex = dynamic_cast<CtGlTexture*>(&tex);
    if (glTex == nullptr)
        return CtRhiError::kUnsupportedFormat;
    if (glTex->owner() != this)
        return CtRhiError::kResourceLimit;
    if (pixels == nullptr)
        return CtRhiError::kUnsupportedFormat;

    const auto& d = glTex->desc();
    const std::size_t bpp =
        d.format == CtRhiPixelFormat::kR8Unorm ? 1u : 4u;
    if (bytesPerRow % bpp != 0)
        return CtRhiError::kUnsupportedFormat; // doc E14
    if (bytesPerRow / bpp < static_cast<std::size_t>(region.width))
        return CtRhiError::kResourceLimit;
    // Subtraction form avoids signed overflow of x + width (review B4).
    if (region.x < 0 || region.y < 0 || region.width <= 0 || region.height <= 0 ||
        region.x > d.width - region.width || region.y > d.height - region.height)
        return CtRhiError::kResourceLimit;

    const GLenum format =
        d.format == CtRhiPixelFormat::kR8Unorm ? kGlRed : kGlRgba;
    CtGlApi& api = m_impl->api;
    api.glBindTexture(kGlTexture2D, glTex->name());
    api.glPixelStorei(kGlUnpackRowLength,
                      static_cast<GLint>(bytesPerRow / bpp));
    api.glTexSubImage2D(kGlTexture2D, 0, region.x, region.y, region.width,
                        region.height, format, kGlUnsignedByte, pixels);
    api.glPixelStorei(kGlUnpackRowLength, 0); // reset (doc 6.3)
    return m_impl->checkEntry();
}

void CtRenderDeviceGl::draw(const CtRhiDrawCmd* cmds, std::size_t count) noexcept {
    if (!enter() || cmds == nullptr)
        return;
    CtGlApi& api = m_impl->api;
    for (std::size_t i = 0; i < count; ++i) {
        const CtRhiDrawCmd& cmd = cmds[i];
        auto* pipeline = dynamic_cast<CtGlPipeline*>(cmd.pipeline);
        if (pipeline == nullptr)
            continue;
        if (pipeline->textured() && cmd.texture == nullptr)
            continue;
        const CtGlTexture* tex = nullptr;
        if (cmd.texture != nullptr) {
            tex = dynamic_cast<const CtGlTexture*>(cmd.texture);
            if (tex == nullptr || tex->owner() != this)
                continue; // cross-context binding is UB (doc 7.4)
        }
        if (cmd.scissor.width <= 0 || cmd.scissor.height <= 0)
            continue; // degenerate scissor, before glScissor

        api.glUseProgram(pipeline->program());
        api.glScissor(cmd.scissor.x, cmd.scissor.y, cmd.scissor.width,
                      cmd.scissor.height);
        api.glBindVertexArray(m_impl->vao);
        if (tex != nullptr) {
            api.glActiveTexture(kGlTexture0);
            api.glBindTexture(kGlTexture2D, tex->name());
        }
        api.glDrawArrays(kGlTriangles,
                         static_cast<GLint>(cmd.firstVertex),
                         static_cast<GLsizei>(cmd.vertexCount));
    }
    if (m_impl->debugLayer)
        m_impl->pollGlError();
}

CtRhiError CtRenderDeviceGl::endFrame() noexcept {
    if (!enter())
        return CtRhiError::kNotInitialized;
    if (!m_impl->inFrame)
        return CtRhiError::kNotInitialized;
    m_impl->inFrame = false;
    m_impl->api.glBindFramebuffer(kGlFramebuffer, 0);
    const CtRhiError e = m_impl->pollGlError();
    return m_impl->debugLayer ? e : CtRhiError::kOk;
}

CtRhiError CtRenderDeviceGl::blitColorTargetToBackbuffer(
    const CtRhiRect& /*dirtyHint*/) noexcept {
    if (!enter())
        return CtRhiError::kNotInitialized;
    if (m_impl->presentHwnd == nullptr)
        return CtRhiError::kOk; // off-screen: the target IS the image
    if (!IsWindow(m_impl->presentHwnd))
        return CtRhiError::kSwapChainFailure; // window destroyed externally

    auto* target = dynamic_cast<CtGlTexture*>(m_impl->lastTarget);
    if (target == nullptr)
        return CtRhiError::kResourceLimit;
    if (target->desc().width != m_impl->swapW ||
        target->desc().height != m_impl->swapH)
        return CtRhiError::kTargetSizeInvalid;

    const CtGlApi& api = m_impl->api;
    // dirtyHint is a compositor hint only; whole-target blit (doc 13 section 5.2).
    api.glBindFramebuffer(kGlFramebuffer, 0); // default FB = current drawable
    api.glViewport(0, 0, m_impl->swapW, m_impl->swapH);
    // GL_SCISSOR_TEST stays ENABLED (doc 12 section 6.3); cover the whole window
    // instead of disabling it, so later frame damage scissor is unaffected.
    api.glScissor(0, 0, m_impl->swapW, m_impl->swapH);
    api.glUseProgram(m_impl->presentProgram);
    api.glActiveTexture(kGlTexture0);
    api.glBindTexture(kGlTexture2D, target->name());
    api.glUniform1i(m_impl->presentTexLoc, 0);
    api.glBindVertexArray(m_impl->presentVao);
    api.glDrawArrays(kGlTriangles, 0, 6); // 1-v flip in the present shader
    return m_impl->checkEntry();
}

CtRhiError CtRenderDeviceGl::present() noexcept {
    if (!enter())
        return CtRhiError::kNotInitialized;
    if (m_impl->presentHwnd == nullptr)
        return CtRhiError::kOk; // off-screen: nothing to present
    if (!IsWindow(m_impl->presentHwnd))
        return CtRhiError::kSwapChainFailure;
    // SwapBuffers is a gdi32 export (already linked); no GL loader entry.
    if (SwapBuffers(m_impl->presentDc) == FALSE)
        return CtRhiError::kSwapChainFailure;
    return CtRhiError::kOk;
}

CtRhiError CtRenderDeviceGl::readRenderTarget(CtRhiReadback& out) noexcept {
    if (!enter())
        return CtRhiError::kNotInitialized;
    CtGlTexture* target = dynamic_cast<CtGlTexture*>(m_impl->lastTarget);
    if (target == nullptr || target->desc().width <= 0 ||
        target->desc().height <= 0)
        return CtRhiError::kReadbackUnsupported;

    const int w = target->desc().width;
    const int h = target->desc().height;
    const std::size_t need = static_cast<std::size_t>(w) *
                             static_cast<std::size_t>(h) * 4u;
    if (need > m_impl->readbackCapacity) {
        std::unique_ptr<std::uint8_t[]> buffer(
            new (std::nothrow) std::uint8_t[need]);
        if (!buffer)
            return CtRhiError::kOutOfDeviceMemory; // reachable, no exception
        m_impl->readback = std::move(buffer);
        m_impl->readbackCapacity = need;
    }

    CtGlApi& api = m_impl->api;
    api.glBindFramebuffer(kGlFramebuffer, m_impl->fbo);
    api.glFramebufferTexture2D(kGlFramebuffer, kGlColorAttachment0,
                               kGlTexture2D, target->name(), 0);
    api.glPixelStorei(kGlPackAlignment, 1);
    api.glReadPixels(0, 0, w, h, kGlRgba, kGlUnsignedByte,
                     m_impl->readback.get());

    out.pixels = m_impl->readback.get();
    out.width = w;
    out.height = h;
    // RHI7/D6: glReadPixels returns the stored encoded bytes verbatim.
    out.format = target->desc().format == CtRhiPixelFormat::kRgba8UnormSrgb
                     ? CtRhiPixelFormat::kRgba8UnormSrgb
                     : CtRhiPixelFormat::kRgba8Unorm;
    out.bytesPerRow = static_cast<std::size_t>(w) * 4u;
    return CtRhiError::kOk;
}

bool CtRenderDeviceGl::readDefaultFramebufferForTest(std::uint8_t top[4],
                                                     std::uint8_t bottom[4],
                                                     int w, int h) noexcept {
    if (!enter() || m_impl->presentHwnd == nullptr || w <= 0 || h <= 0)
        return false;
    const std::size_t bytes = static_cast<std::size_t>(w) *
                              static_cast<std::size_t>(h) * 4u;
    std::unique_ptr<std::uint8_t[]> buf(new (std::nothrow) std::uint8_t[bytes]);
    if (!buf)
        return false;
    const CtGlApi& api = m_impl->api;
    api.glBindFramebuffer(kGlFramebuffer, 0); // default FB = current drawable
    api.glPixelStorei(kGlPackAlignment, 1);
    api.glReadPixels(0, 0, w, h, kGlRgba, kGlUnsignedByte, buf.get());
    // GL row 0 = screen bottom; row h-1 = screen top.
    const std::size_t bottomRow = 0;
    const std::size_t topRow = static_cast<std::size_t>(h - 1) *
                               static_cast<std::size_t>(w) * 4u;
    const std::size_t x = static_cast<std::size_t>(w / 2) * 4u;
    for (int c = 0; c < 4; ++c) {
        bottom[c] = buf[bottomRow + x + static_cast<std::size_t>(c)];
        top[c] = buf[topRow + x + static_cast<std::size_t>(c)];
    }
    return true;
}

} // namespace crisp::rhi

#endif // CRISP_RHI_OPENGL
