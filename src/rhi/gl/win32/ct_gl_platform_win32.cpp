// ct_gl_platform_win32.cpp - WGL entry resolution, surfaces and factory (B1).

#include "gl/win32/ct_gl_platform_win32.h"

#ifdef CRISP_RHI_OPENGL

#include <new>

#include "gl/ct_gl_loader.h"

namespace crisp::rhi::gl::win32 {

CtGlPlatformWin32::CtGlPlatformWin32() noexcept
    : m_module(::GetModuleHandleW(L"opengl32.dll")) {}

CtGlPlatformWin32::~CtGlPlatformWin32() { destroyContext(); }

void* CtGlPlatformWin32::resolveEntry(const char* name) noexcept {
    if (m_module == nullptr || name == nullptr)
        return nullptr;
    // wglGetProcAddress is a plain opengl32 export; reject the ICD sentinels
    // and fall back to the DLL export for GL 1.1 names.
    void* entry = reinterpret_cast<void*>(::wglGetProcAddress(name));
    if (entry == nullptr || entry == reinterpret_cast<void*>(1) ||
        entry == reinterpret_cast<void*>(2) ||
        entry == reinterpret_cast<void*>(3) ||
        entry == reinterpret_cast<void*>(-1)) {
        entry = reinterpret_cast<void*>(::GetProcAddress(m_module, name));
    }
    if (entry == nullptr)
        bootDiagRecordMissing(name);
    return entry;
}

bool CtGlPlatformWin32::resolveBootstrapEntries(
    GlBootstrapSlots& slots) noexcept {
    slots.extensionString = resolveEntry("wglGetExtensionsStringARB");
    slots.createContextAttribs = resolveEntry("wglCreateContextAttribsARB");
    m_getExtensions = reinterpret_cast<PFN_wglGetExtensionsStringARB>(
        slots.extensionString);
    m_createContextAttribs = reinterpret_cast<PFN_wglCreateContextAttribsARB>(
        slots.createContextAttribs);
    return m_getExtensions != nullptr && m_createContextAttribs != nullptr;
}

CtRhiError CtGlPlatformWin32::createSurface(
    GlNativeHandle native, GlDrawable* outDrawable, int* outWidth,
    int* outHeight, int* outPixelFormat) noexcept {
    if (outDrawable == nullptr || outWidth == nullptr ||
        outHeight == nullptr || outPixelFormat == nullptr)
        return CtRhiError::kNotInitialized;
    *outDrawable = nullptr;
    *outWidth = 0;
    *outHeight = 0;
    *outPixelFormat = 0;
    if (!isValidSurface(native, nullptr))
        return CtRhiError::kSurfaceNotAttached;

    const HWND hwnd = static_cast<HWND>(native);
    RECT rc{};
    if (!::GetClientRect(hwnd, &rc))
        return CtRhiError::kTargetSizeInvalid;
    const int clientW = rc.right - rc.left;
    const int clientH = rc.bottom - rc.top;
    if (clientW <= 0 || clientH <= 0)
        return CtRhiError::kTargetSizeInvalid;

    const HDC dc = ::GetDC(hwnd);
    if (dc == nullptr)
        return CtRhiError::kSwapChainFailure;
    const int targetFormat = ::GetPixelFormat(dc);
    const int helperFormat = ::GetPixelFormat(m_hdc);
    if (targetFormat == 0) {
        PIXELFORMATDESCRIPTOR pfd{};
        if (helperFormat == 0 ||
            ::DescribePixelFormat(m_hdc, helperFormat, sizeof(pfd), &pfd) == 0 ||
            ::SetPixelFormat(dc, helperFormat, &pfd) == FALSE) {
            ::ReleaseDC(hwnd, dc);
            return CtRhiError::kSwapChainFailure;
        }
    } else if (targetFormat != helperFormat) {
        ::ReleaseDC(hwnd, dc);
        return CtRhiError::kSwapChainFailure;
    }

    *outDrawable = static_cast<GlDrawable>(dc);
    *outWidth = clientW;
    *outHeight = clientH;
    *outPixelFormat = (targetFormat != 0) ? targetFormat : helperFormat;
    return CtRhiError::kOk;
}

void CtGlPlatformWin32::destroySurface(GlNativeHandle native,
                                       GlDrawable drawable) noexcept {
    if (drawable == nullptr || native == nullptr)
        return;
    const HWND hwnd = static_cast<HWND>(native);
    if (::IsWindow(hwnd))
        ::ReleaseDC(hwnd, static_cast<HDC>(drawable));
}

bool CtGlPlatformWin32::isValidSurface(GlNativeHandle native,
                                       GlDrawable /*drawable*/) const noexcept {
    return native != nullptr && ::IsWindow(static_cast<HWND>(native)) != FALSE;
}

bool CtGlPlatformWin32::supportsSurfaces() const noexcept { return true; }

bool CtGlPlatformWin32::getSurfaceSize(GlNativeHandle native, int* outWidth,
                                       int* outHeight) const noexcept {
    if (native == nullptr || outWidth == nullptr || outHeight == nullptr)
        return false;
    RECT rc{};
    if (!::GetClientRect(static_cast<HWND>(native), &rc))
        return false;
    *outWidth = rc.right - rc.left;
    *outHeight = rc.bottom - rc.top;
    return *outWidth > 0 && *outHeight > 0;
}

bool CtGlPlatformWin32::swapBuffers(GlDrawable drawable) noexcept {
    return drawable != nullptr &&
           ::SwapBuffers(static_cast<HDC>(drawable)) != FALSE;
}

} // namespace crisp::rhi::gl::win32

namespace crisp::rhi::gl {

std::unique_ptr<CtGlPlatform> createGlPlatform() noexcept {
    return std::unique_ptr<CtGlPlatform>(
        new (std::nothrow) win32::CtGlPlatformWin32());
}

} // namespace crisp::rhi::gl

#endif // CRISP_RHI_OPENGL
