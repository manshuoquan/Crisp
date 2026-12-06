// ct_gl_platform_egl.cpp - Linux EGL surfaceless platform (B2).
// This is the ONLY translation unit that includes EGL headers and the only
// place where EGL/GL/dlsym symbols are resolved on non-Windows hosts.

#include "gl/ct_gl_platform.h"

#ifdef CRISP_RHI_OPENGL

#include <dlfcn.h>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>

#include <EGL/egl.h>
#include <EGL/eglext.h>

#include "gl/ct_gl_loader.h"

#if defined(CRISP_RHI_EGL_X11)
#include "platform/ct_x11_window_handle.h"
#endif

namespace crisp::rhi::gl::egl {
namespace {

constexpr EGLint kPbufferSize = 1;
constexpr EGLint kEglMajor15 = 1;
constexpr EGLint kEglMinor15 = 5;
constexpr std::size_t kMaxWindowSurfaces = 4;
constexpr std::uintptr_t kMinValidHandleAddress = 0x1000u;

#if defined(CRISP_RHI_EGL_X11)
struct SurfaceSlot final {
    EGLSurface surface = EGL_NO_SURFACE;
    GlNativeHandle native = nullptr;
    std::uint64_t magic = 0;
    std::uintptr_t window = 0;
    std::uint64_t generation = 0;
};
#endif

/// True when `extensions` advertises `name` as a whole token.
bool hasExtension(const char* extensions, const char* name) noexcept {
    if (extensions == nullptr || name == nullptr)
        return false;
    const char* found = std::strstr(extensions, name);
    while (found != nullptr) {
        const char* end = found + std::strlen(name);
        const bool leftBoundary = found == extensions || found[-1] == ' ';
        if (leftBoundary && (*end == '\0' || *end == ' '))
            return true;
        found = std::strstr(end, name);
    }
    return false;
}

bool isAtLeastEgl15(EGLint major, EGLint minor) noexcept {
    return major > kEglMajor15 ||
           (major == kEglMajor15 && minor >= kEglMinor15);
}

} // namespace

/// EGL platform state: display, config, core context and an optional pbuffer
/// drawable. Surfaceless is the default; an X11 window bridge is compiled in
/// via CRISP_RHI_EGL_X11. No GBM/Qt dependency. All EGL resources are released
/// by destroyContext().
class CtGlPlatformEgl final : public CtGlPlatform {
public:
    CtGlPlatformEgl() noexcept = default;
    ~CtGlPlatformEgl() override { destroyContext(); }

    CtGlPlatformEgl(const CtGlPlatformEgl&) = delete;
    CtGlPlatformEgl& operator=(const CtGlPlatformEgl&) = delete;
    CtGlPlatformEgl(CtGlPlatformEgl&&) = delete;
    CtGlPlatformEgl& operator=(CtGlPlatformEgl&&) = delete;

    bool createOffscreenContext(int major, int minor,
                                CtRhiError& err) noexcept override;
    bool isCurrent() const noexcept override;
    bool makeCurrent(GlDrawable drawable, GlContext context) noexcept override;
    GlContext context() const noexcept override;
    GlContext getCurrentContext() const noexcept override;
    GlDrawable currentDrawable() const noexcept override;
    GlDrawable offscreenDrawable() const noexcept override;
    void resetCurrent() noexcept override;
    void destroyContext() noexcept override;

    void* resolveEntry(const char* name) noexcept override;
    bool resolveBootstrapEntries(GlBootstrapSlots& slots) noexcept override;

    CtRhiError createSurface(GlNativeHandle native, GlDrawable* outDrawable,
                             int* outWidth, int* outHeight,
                             int* outPixelFormat) noexcept override;
    void destroySurface(GlNativeHandle native,
                        GlDrawable drawable) noexcept override;
    bool isValidSurface(GlNativeHandle native,
                        GlDrawable drawable) const noexcept override;
    bool supportsSurfaces() const noexcept override;
    bool getSurfaceSize(GlNativeHandle native, int* outWidth,
                        int* outHeight) const noexcept override;
    bool swapBuffers(GlDrawable drawable) noexcept override;

private:
    bool initializeDisplay() noexcept;
    bool chooseConfig() noexcept;
    bool createCoreContext(const char* extensions, int major,
                           int minor) noexcept;
    bool createPbufferSurface() noexcept;
#if defined(CRISP_RHI_EGL_X11)
    const crisp::platform::CtX11WindowHandle* validateNative(
        GlNativeHandle native) const noexcept;
    int findSurfaceIndex(GlDrawable drawable) const noexcept;
    int findSurfaceIndexByNative(GlNativeHandle native) const noexcept;
    void destroyWindowSurfaces() noexcept;
#endif

    EGLDisplay m_display = EGL_NO_DISPLAY;
    EGLConfig m_config = nullptr;
    EGLContext m_context = EGL_NO_CONTEXT;
    EGLSurface m_surface = EGL_NO_SURFACE;
    EGLint m_eglMajor = 0;
    EGLint m_eglMinor = 0;
#if defined(CRISP_RHI_EGL_X11)
    SurfaceSlot m_windowSurfaces[kMaxWindowSurfaces]{};
    bool m_x11Display = false;
#endif
};

/// Step 1-3: bind OpenGL, try the surfaceless platform display first and fall
/// back to the default display. EGL 1.5 / surfaceless extensions are recorded
/// for step 6.
bool CtGlPlatformEgl::initializeDisplay() noexcept {
    if (eglBindAPI(EGL_OPENGL_API) != EGL_TRUE)
        return false;
    auto getPlatformDisplay =
        reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
            eglGetProcAddress("eglGetPlatformDisplayEXT"));
#if defined(CRISP_RHI_EGL_X11)
    m_x11Display = false;
    const char* requestedPlatform = std::getenv("EGL_PLATFORM");
    if (requestedPlatform != nullptr &&
        std::strcmp(requestedPlatform, "x11") == 0) {
        EGLDisplay x11Display = getPlatformDisplay != nullptr
            ? getPlatformDisplay(EGL_PLATFORM_X11_KHR, EGL_DEFAULT_DISPLAY,
                                 nullptr)
            : eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (x11Display != EGL_NO_DISPLAY &&
            eglInitialize(x11Display, &m_eglMajor, &m_eglMinor) == EGL_TRUE) {
            m_display = x11Display;
            m_x11Display = true;
            return true;
        }
        if (x11Display != EGL_NO_DISPLAY)
            (void)eglTerminate(x11Display);
        m_eglMajor = 0;
        m_eglMinor = 0;
    }
#endif
    if (getPlatformDisplay != nullptr) {
        EGLDisplay surfaceless =
            getPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, nullptr, nullptr);
        if (surfaceless != EGL_NO_DISPLAY &&
            eglInitialize(surfaceless, &m_eglMajor, &m_eglMinor) == EGL_TRUE) {
            m_display = surfaceless;
            return true;
        }
        if (surfaceless != EGL_NO_DISPLAY)
            (void)eglTerminate(surfaceless);
        m_eglMajor = 0;
        m_eglMinor = 0;
    }
    m_display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (m_display == EGL_NO_DISPLAY)
        return false;
    if (eglInitialize(m_display, &m_eglMajor, &m_eglMinor) != EGL_TRUE) {
        (void)eglTerminate(m_display);
        m_display = EGL_NO_DISPLAY;
        return false;
    }
    return true;
}

/// Step 4: RGBA8 + depth24 config with an OpenGL renderable/pbuffer bit.
bool CtGlPlatformEgl::chooseConfig() noexcept {
    EGLint surfaceBits = EGL_PBUFFER_BIT;
#if defined(CRISP_RHI_EGL_X11)
    if (m_x11Display)
        surfaceBits = EGL_WINDOW_BIT | EGL_PBUFFER_BIT;
#endif
    const EGLint attribs[] = {
        EGL_SURFACE_TYPE, surfaceBits,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8,
        EGL_DEPTH_SIZE, 24,
        EGL_NONE,
    };
    EGLint count = 0;
    return eglChooseConfig(m_display, attribs, &m_config, 1, &count) ==
               EGL_TRUE &&
           count > 0;
}

/// Step 5: request exactly 3.3 core. EGL 1.5 uses the core names; older EGL
/// uses the EGL_KHR_create_context aliases.
bool CtGlPlatformEgl::createCoreContext(const char* extensions, int major,
                                        int minor) noexcept {
    const bool modern = isAtLeastEgl15(m_eglMajor, m_eglMinor);
    if (!modern && !hasExtension(extensions, "EGL_KHR_create_context"))
        return false;
    EGLint attribs[8] = {};
    int count = 0;
    if (modern) {
#ifdef EGL_CONTEXT_MAJOR_VERSION
        attribs[count++] = EGL_CONTEXT_MAJOR_VERSION;
        attribs[count++] = static_cast<EGLint>(major);
        attribs[count++] = EGL_CONTEXT_MINOR_VERSION;
        attribs[count++] = static_cast<EGLint>(minor);
        attribs[count++] = EGL_CONTEXT_OPENGL_PROFILE_MASK;
        attribs[count++] = EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT;
#else
        attribs[count++] = EGL_CONTEXT_MAJOR_VERSION_KHR;
        attribs[count++] = static_cast<EGLint>(major);
        attribs[count++] = EGL_CONTEXT_MINOR_VERSION_KHR;
        attribs[count++] = static_cast<EGLint>(minor);
        attribs[count++] = EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR;
        attribs[count++] = EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR;
#endif
    } else {
        attribs[count++] = EGL_CONTEXT_MAJOR_VERSION_KHR;
        attribs[count++] = static_cast<EGLint>(major);
        attribs[count++] = EGL_CONTEXT_MINOR_VERSION_KHR;
        attribs[count++] = static_cast<EGLint>(minor);
        attribs[count++] = EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR;
        attribs[count++] = EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR;
    }
    attribs[count] = EGL_NONE;
    m_context = eglCreateContext(m_display, m_config, EGL_NO_CONTEXT, attribs);
    return m_context != EGL_NO_CONTEXT;
}

/// Step 6 fallback: a 1x1 pbuffer drawable when the driver cannot bind
/// EGL_NO_SURFACE.
bool CtGlPlatformEgl::createPbufferSurface() noexcept {
    const EGLint attribs[] = {
        EGL_WIDTH, kPbufferSize,
        EGL_HEIGHT, kPbufferSize,
        EGL_NONE,
    };
    m_surface = eglCreatePbufferSurface(m_display, m_config, attribs);
    return m_surface != EGL_NO_SURFACE;
}

bool CtGlPlatformEgl::createOffscreenContext(int major, int minor,
                                             CtRhiError& err) noexcept {
    err = CtRhiError::kDeviceCreationFailed;
    if (!initializeDisplay())
        return false;
    const char* extensions = eglQueryString(m_display, EGL_EXTENSIONS);
    const bool surfaceless =
        isAtLeastEgl15(m_eglMajor, m_eglMinor) ||
        hasExtension(extensions, "EGL_KHR_surfaceless_context");
    if (!chooseConfig() || !createCoreContext(extensions, major, minor))
        return false;
    if (!surfaceless && !createPbufferSurface())
        return false;
    if (!makeCurrent(offscreenDrawable(), context()))
        return false;
    err = CtRhiError::kOk;
    return true;
}

bool CtGlPlatformEgl::isCurrent() const noexcept {
    return m_context != EGL_NO_CONTEXT && eglGetCurrentContext() == m_context;
}

bool CtGlPlatformEgl::makeCurrent(GlDrawable drawable,
                                  GlContext contextValue) noexcept {
    if (m_display == EGL_NO_DISPLAY)
        return false;
    EGLSurface surface = static_cast<EGLSurface>(drawable);
    EGLContext ctx = static_cast<EGLContext>(contextValue);
    return eglMakeCurrent(m_display, surface, surface, ctx) == EGL_TRUE;
}

GlContext CtGlPlatformEgl::context() const noexcept {
    return static_cast<GlContext>(m_context);
}

GlContext CtGlPlatformEgl::getCurrentContext() const noexcept {
    return static_cast<GlContext>(eglGetCurrentContext());
}

GlDrawable CtGlPlatformEgl::currentDrawable() const noexcept {
    return static_cast<GlDrawable>(eglGetCurrentSurface(EGL_DRAW));
}

GlDrawable CtGlPlatformEgl::offscreenDrawable() const noexcept {
    return static_cast<GlDrawable>(m_surface);
}

void CtGlPlatformEgl::resetCurrent() noexcept {
    if (m_display == EGL_NO_DISPLAY)
        return;
    (void)eglMakeCurrent(m_display, EGL_NO_SURFACE, EGL_NO_SURFACE,
                         EGL_NO_CONTEXT);
}

void CtGlPlatformEgl::destroyContext() noexcept {
    if (m_display == EGL_NO_DISPLAY)
        return;
    resetCurrent();
#if defined(CRISP_RHI_EGL_X11)
    destroyWindowSurfaces();
#endif
    if (m_surface != EGL_NO_SURFACE) {
        (void)eglDestroySurface(m_display, m_surface);
        m_surface = EGL_NO_SURFACE;
    }
    if (m_context != EGL_NO_CONTEXT) {
        (void)eglDestroyContext(m_display, m_context);
        m_context = EGL_NO_CONTEXT;
    }
    (void)eglTerminate(m_display);
    m_display = EGL_NO_DISPLAY;
    m_config = nullptr;
}

void* CtGlPlatformEgl::resolveEntry(const char* name) noexcept {
    if (name == nullptr)
        return nullptr;
    // eglGetProcAddress returns a function-pointer typedef; POSIX/GCC allow
    // its reinterpretation as void*. dlsym already returns void*. CMake keeps
    // libGL in DT_NEEDED so those symbols are visible to RTLD_DEFAULT.
    void* entry = reinterpret_cast<void*>(eglGetProcAddress(name));
    if (entry == nullptr)
        entry = dlsym(RTLD_DEFAULT, name);
    if (entry == nullptr)
        bootDiagRecordMissing(name);
    return entry;
}

bool CtGlPlatformEgl::resolveBootstrapEntries(
    GlBootstrapSlots& slots) noexcept {
    slots.extensionString = nullptr;
    slots.createContextAttribs = nullptr;
    return true;
}

bool CtGlPlatformEgl::supportsSurfaces() const noexcept {
#if defined(CRISP_RHI_EGL_X11)
    return m_x11Display && m_config != nullptr;
#else
    return false;
#endif
}

#if defined(CRISP_RHI_EGL_X11)
const crisp::platform::CtX11WindowHandle* CtGlPlatformEgl::validateNative(
    GlNativeHandle native) const noexcept {
    if (native == nullptr)
        return nullptr;
    const auto address = reinterpret_cast<std::uintptr_t>(native);
    if ((address % alignof(crisp::platform::CtX11WindowHandle)) != 0 ||
        address < kMinValidHandleAddress)
        return nullptr;
    const auto* handle =
        static_cast<const crisp::platform::CtX11WindowHandle*>(native);
    if (handle->m_magic != crisp::platform::kX11WindowHandleMagic ||
        handle->m_generation == 0 || handle->m_display == nullptr ||
        handle->m_window == 0)
        return nullptr;
    return handle;
}

int CtGlPlatformEgl::findSurfaceIndex(GlDrawable drawable) const noexcept {
    for (std::size_t i = 0; i < kMaxWindowSurfaces; ++i) {
        if (m_windowSurfaces[i].surface != EGL_NO_SURFACE &&
            m_windowSurfaces[i].surface == static_cast<EGLSurface>(drawable))
            return static_cast<int>(i);
    }
    return -1;
}

int CtGlPlatformEgl::findSurfaceIndexByNative(
    GlNativeHandle native) const noexcept {
    for (std::size_t i = 0; i < kMaxWindowSurfaces; ++i) {
        if (m_windowSurfaces[i].surface != EGL_NO_SURFACE &&
            m_windowSurfaces[i].native == native)
            return static_cast<int>(i);
    }
    return -1;
}

void CtGlPlatformEgl::destroyWindowSurfaces() noexcept {
    for (std::size_t i = 0; i < kMaxWindowSurfaces; ++i) {
        if (m_windowSurfaces[i].surface == EGL_NO_SURFACE)
            continue;
        (void)eglDestroySurface(m_display, m_windowSurfaces[i].surface);
        m_windowSurfaces[i] = SurfaceSlot{};
    }
}
#endif

CtRhiError CtGlPlatformEgl::createSurface(
    GlNativeHandle native, GlDrawable* outDrawable, int* outWidth,
    int* outHeight, int* outPixelFormat) noexcept {
    if (outDrawable != nullptr)
        *outDrawable = nullptr;
    if (outWidth != nullptr)
        *outWidth = 0;
    if (outHeight != nullptr)
        *outHeight = 0;
    if (outPixelFormat != nullptr)
        *outPixelFormat = 0;
#if !defined(CRISP_RHI_EGL_X11)
    (void)native;
    return CtRhiError::kUnsupportedOperation;
#else
    if (!supportsSurfaces())
        return CtRhiError::kUnsupportedOperation;
    const auto* handle = validateNative(native);
    if (handle == nullptr)
        return CtRhiError::kSurfaceNotAttached;
    int index = -1;
    for (std::size_t i = 0; i < kMaxWindowSurfaces; ++i) {
        if (m_windowSurfaces[i].surface == EGL_NO_SURFACE) {
            index = static_cast<int>(i);
            break;
        }
    }
    if (index < 0)
        return CtRhiError::kResourceLimit;
    EGLSurface surface = eglCreateWindowSurface(
        m_display, m_config,
        static_cast<EGLNativeWindowType>(handle->m_window), nullptr);
    if (surface == EGL_NO_SURFACE)
        return CtRhiError::kDeviceCreationFailed;
    EGLint width = 0;
    EGLint height = 0;
    if (eglQuerySurface(m_display, surface, EGL_WIDTH, &width) != EGL_TRUE ||
        eglQuerySurface(m_display, surface, EGL_HEIGHT, &height) != EGL_TRUE) {
        (void)eglDestroySurface(m_display, surface);
        return CtRhiError::kDeviceCreationFailed;
    }
    SurfaceSlot& slot = m_windowSurfaces[static_cast<std::size_t>(index)];
    slot.surface = surface;
    slot.native = native;
    slot.magic = handle->m_magic;
    slot.window = handle->m_window;
    slot.generation = handle->m_generation;
    if (outDrawable != nullptr)
        *outDrawable = static_cast<GlDrawable>(surface);
    if (outWidth != nullptr)
        *outWidth = static_cast<int>(width);
    if (outHeight != nullptr)
        *outHeight = static_cast<int>(height);
    return CtRhiError::kOk;
#endif
}

void CtGlPlatformEgl::destroySurface(GlNativeHandle native,
                                     GlDrawable drawable) noexcept {
#if defined(CRISP_RHI_EGL_X11)
    const int index = findSurfaceIndex(drawable);
    if (index < 0)
        return;
    SurfaceSlot& slot = m_windowSurfaces[static_cast<std::size_t>(index)];
    if (slot.native != native)
        return;
    (void)eglDestroySurface(m_display, slot.surface);
    slot = SurfaceSlot{};
#else
    (void)native;
    (void)drawable;
#endif
}

bool CtGlPlatformEgl::isValidSurface(GlNativeHandle native,
                                     GlDrawable drawable) const noexcept {
#if !defined(CRISP_RHI_EGL_X11)
    (void)native;
    (void)drawable;
    return false;
#else
    if (!supportsSurfaces())
        return false;
    const auto* handle = validateNative(native);
    if (handle == nullptr)
        return false;
    if (drawable == nullptr)
        return true;
    const int index = findSurfaceIndex(drawable);
    if (index < 0)
        return false;
    const SurfaceSlot& slot = m_windowSurfaces[static_cast<std::size_t>(index)];
    return slot.native == native && slot.magic == handle->m_magic &&
           slot.window == handle->m_window &&
           slot.generation == handle->m_generation;
#endif
}

bool CtGlPlatformEgl::getSurfaceSize(GlNativeHandle native, int* outWidth,
                                     int* outHeight) const noexcept {
#if !defined(CRISP_RHI_EGL_X11)
    (void)native;
    (void)outWidth;
    (void)outHeight;
    return false;
#else
    if (!supportsSurfaces())
        return false;
    const auto* handle = validateNative(native);
    if (handle == nullptr)
        return false;
    const int index = findSurfaceIndexByNative(native);
    if (index < 0)
        return false;
    const SurfaceSlot& slot = m_windowSurfaces[static_cast<std::size_t>(index)];
    if (slot.window != handle->m_window ||
        slot.generation != handle->m_generation)
        return false;
    EGLint width = 0;
    EGLint height = 0;
    if (eglQuerySurface(m_display, slot.surface, EGL_WIDTH, &width) !=
            EGL_TRUE ||
        eglQuerySurface(m_display, slot.surface, EGL_HEIGHT, &height) !=
            EGL_TRUE)
        return false;
    if (outWidth != nullptr)
        *outWidth = static_cast<int>(width);
    if (outHeight != nullptr)
        *outHeight = static_cast<int>(height);
    return true;
#endif
}

bool CtGlPlatformEgl::swapBuffers(GlDrawable drawable) noexcept {
#if defined(CRISP_RHI_EGL_X11)
    const int index = findSurfaceIndex(drawable);
    if (index >= 0) {
        return eglSwapBuffers(
                   m_display,
                   m_windowSurfaces[static_cast<std::size_t>(index)].surface) ==
               EGL_TRUE;
    }
#else
    (void)drawable;
#endif
    return true; // off-screen present is a successful no-op
}

} // namespace crisp::rhi::gl::egl

namespace crisp::rhi::gl {

std::unique_ptr<CtGlPlatform> createGlPlatform() noexcept {
    return std::unique_ptr<CtGlPlatform>(
        new (std::nothrow) egl::CtGlPlatformEgl());
}

} // namespace crisp::rhi::gl

#endif // CRISP_RHI_OPENGL
