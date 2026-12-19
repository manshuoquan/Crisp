#pragma once

// ct_gl_platform.h - platform-independent OpenGL host abstraction (B1).
// The common GL layer calls this interface only; WGL/EGL types and calls stay
// in gl/win32/ and gl/egl/ respectively.

#ifdef CRISP_RHI_OPENGL

#include <memory>

#include "ct_rhi_types.h" // CtRhiError (enum class: no portable fwd decl)

namespace crisp::rhi::gl {

using GlNativeHandle = void*; ///< opaque native window handle
using GlDrawable = void*;     ///< opaque platform drawable (window or pbuffer)
using GlContext = void*;      ///< opaque rendering context

/// Bootstrap entries are carried as void* so that no platform function-pointer
/// type leaks into the common header. A platform casts them to its own PFNs.
struct GlBootstrapSlots final {
    void* extensionString = nullptr;     ///< WGL extension-string query, if any
    void* createContextAttribs = nullptr; ///< WGL core-context factory, if any
};

/// Host services required by the common GL device. Every method is noexcept
/// and uses only the opaque handle types above.
class CtGlPlatform {
public:
    virtual ~CtGlPlatform() = default;

    /// Create an off-screen context of the requested version and make it
    /// current. Bootstrap is platform-specific: Win32 resolves WGL entries
    /// before creating the core context; EGL performs no bootstrap resolution.
    /// nativeDisplay is forwarded unchanged by the common GL layer. Win32
    /// ignores it; the EGL backend interprets a non-null value as a wl_display*
    /// only when EGL_PLATFORM=wayland is selected at run time. The default
    /// keeps every existing 3-argument call site source-compatible.
    virtual bool createOffscreenContext(int major, int minor, CtRhiError& err,
                                        void* nativeDisplay = nullptr) noexcept = 0;

    /// True when this platform's context is current on the calling thread.
    virtual bool isCurrent() const noexcept = 0;

    /// Bind `context` to `drawable`; a null context unbinds the current one.
    virtual bool makeCurrent(GlDrawable drawable,
                             GlContext context) noexcept = 0;

    /// The context owned by this platform, or null before bootstrap.
    virtual GlContext context() const noexcept = 0;

    /// Context/drawable currently bound on the calling thread.
    virtual GlContext getCurrentContext() const noexcept = 0;
    virtual GlDrawable currentDrawable() const noexcept = 0;

    /// Drawable used by the off-screen context, for rollback after a failed
    /// window drawable switch.
    virtual GlDrawable offscreenDrawable() const noexcept = 0;

    /// Unbind the current context without destroying it.
    virtual void resetCurrent() noexcept = 0;

    /// Destroy every context and host object owned by this platform.
    virtual void destroyContext() noexcept = 0;

    /// Resolve one GL command entry. Module handles and libraries are private
    /// to the platform implementation.
    virtual void* resolveEntry(const char* name) noexcept = 0;

    /// Fill the two optional bootstrap slots. Win32 resolves WGL extensions;
    /// other platforms leave them null and return true.
    virtual bool resolveBootstrapEntries(GlBootstrapSlots& slots) noexcept = 0;

    /// Validate a native handle, acquire its drawable and report its client
    /// area. Returns the RHI error mapping used by registerSurface().
    virtual CtRhiError createSurface(GlNativeHandle native,
                                     GlDrawable* outDrawable,
                                     int* outWidth, int* outHeight,
                                     int* outPixelFormat) noexcept = 0;

    /// Release a drawable previously returned by createSurface().
    virtual void destroySurface(GlNativeHandle native,
                                GlDrawable drawable) noexcept = 0;

    /// True while the native handle and its drawable are still usable.
    virtual bool isValidSurface(GlNativeHandle native,
                                GlDrawable drawable) const noexcept = 0;

    /// False on platforms that only support off-screen contexts (B2 Linux).
    /// registerSurface() still maps invalid handles to kSurfaceNotAttached.
    virtual bool supportsSurfaces() const noexcept = 0;

    /// Refresh the client area of an already-registered native handle.
    virtual bool getSurfaceSize(GlNativeHandle native, int* outWidth,
                                int* outHeight) const noexcept = 0;

    /// Present the current drawable. Off-screen platforms return true.
    virtual bool swapBuffers(GlDrawable drawable) noexcept = 0;
};

/// Allocate the platform for the compiled target. Returns nullptr only on
/// allocation failure; the caller reports kOutOfDeviceMemory.
std::unique_ptr<CtGlPlatform> createGlPlatform() noexcept;

} // namespace crisp::rhi::gl

#endif // CRISP_RHI_OPENGL
