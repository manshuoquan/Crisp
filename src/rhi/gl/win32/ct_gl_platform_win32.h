#pragma once

// ct_gl_platform_win32.h - WGL/HWND implementation of CtGlPlatform (B1).
// This header is the ONLY place outside gl/win32/ that may name Win32 types.

#ifdef CRISP_RHI_OPENGL

#include <windows.h>

#include "gl/ct_gl_api.h"
#include "gl/ct_gl_platform.h"

namespace crisp::rhi::gl::win32 {

// WGL_ARB_create_context attribute names and profile bits.
inline constexpr int kWglContextMajorVersionArb = 0x2091;
inline constexpr int kWglContextMinorVersionArb = 0x2092;
inline constexpr int kWglContextFlagsArb = 0x2094;
inline constexpr int kWglContextProfileMaskArb = 0x9126;
inline constexpr int kWglContextCoreProfileBitArb = 0x00000001;

using PFN_wglGetExtensionsStringARB =
    const char*(CRISP_GL_CALL*)(HDC);
using PFN_wglCreateContextAttribsARB =
    HGLRC(CRISP_GL_CALL*)(HDC, HGLRC, const int*);

/// Win32 platform state: hidden helper window/DC, temporary + core contexts,
/// WGL bootstrap entries and the opengl32 module handle. All Win32 resources
/// are released by destroyContext() and by this object's destructor.
class CtGlPlatformWin32 final : public CtGlPlatform {
public:
    CtGlPlatformWin32() noexcept;
    ~CtGlPlatformWin32() override;

    CtGlPlatformWin32(const CtGlPlatformWin32&) = delete;
    CtGlPlatformWin32& operator=(const CtGlPlatformWin32&) = delete;
    CtGlPlatformWin32(CtGlPlatformWin32&&) = delete;
    CtGlPlatformWin32& operator=(CtGlPlatformWin32&&) = delete;

    bool createOffscreenContext(int major, int minor, CtRhiError& err,
                                void* nativeDisplay) noexcept override;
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
    bool ensureWindowClass() noexcept;
    bool createWindowAndDc() noexcept;
    bool hasCreateContextExtension() const noexcept;

    HMODULE m_module = nullptr;
    HWND m_hwnd = nullptr;
    HDC m_hdc = nullptr;
    HGLRC m_tempCtx = nullptr;
    HGLRC m_coreCtx = nullptr;
    PFN_wglGetExtensionsStringARB m_getExtensions = nullptr;
    PFN_wglCreateContextAttribsARB m_createContextAttribs = nullptr;
};

} // namespace crisp::rhi::gl::win32

#endif // CRISP_RHI_OPENGL
