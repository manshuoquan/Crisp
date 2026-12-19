// ct_gl_context_win32.cpp - WGL bootstrap and context RAII (B1).
// Moved verbatim in behaviour from the old common ct_gl_context.cpp.

#include "gl/win32/ct_gl_platform_win32.h"

#ifdef CRISP_RHI_OPENGL

#include <cstring>

namespace crisp::rhi::gl::win32 {
namespace {

constexpr wchar_t kHelperClassName[] = L"CRISP_RHI_GL_HELPER";

/// Fill every pixel-format field explicitly (doc section 3.4 trap 2).
void fillPixelFormat(PIXELFORMATDESCRIPTOR& pfd) noexcept {
    std::memset(&pfd, 0, sizeof(pfd));
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cAlphaBits = 8;
    pfd.iLayerType = PFD_MAIN_PLANE;
    pfd.cDepthBits = 0; // only an FBO is ever rendered to
}

} // namespace

/// Register the process-wide helper class once; it is never unregistered.
bool CtGlPlatformWin32::ensureWindowClass() noexcept {
    static const bool s_ok = [] {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kHelperClassName;
        return RegisterClassExW(&wc) != 0 ||
               GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    }();
    return s_ok;
}

/// Create the hidden window and choose its OpenGL-capable pixel format.
bool CtGlPlatformWin32::createWindowAndDc() noexcept {
    if (!ensureWindowClass())
        return false;
    m_hwnd = CreateWindowExW(0, kHelperClassName, L"crisp_rhi_gl", WS_POPUP,
                             0, 0, 16, 16, nullptr, nullptr,
                             GetModuleHandleW(nullptr), nullptr);
    if (m_hwnd == nullptr)
        return false;
    m_hdc = GetDC(m_hwnd);
    if (m_hdc == nullptr)
        return false;
    PIXELFORMATDESCRIPTOR pfd{};
    fillPixelFormat(pfd);
    const int format = ChoosePixelFormat(m_hdc, &pfd);
    return format != 0 && SetPixelFormat(m_hdc, format, &pfd) != FALSE;
}

bool CtGlPlatformWin32::hasCreateContextExtension() const noexcept {
    if (m_getExtensions == nullptr)
        return false;
    const char* exts = m_getExtensions(m_hdc);
    return exts != nullptr &&
           std::strstr(exts, "WGL_ARB_create_context") != nullptr;
}

bool CtGlPlatformWin32::createOffscreenContext(
    int major, int minor, CtRhiError& err, void* nativeDisplay) noexcept {
    (void)nativeDisplay; // WGL bootstrap does not consume a native display
    err = CtRhiError::kDeviceCreationFailed;
    if (m_module == nullptr || !createWindowAndDc())
        return false;

    m_tempCtx = wglCreateContext(m_hdc);
    if (m_tempCtx == nullptr || !makeCurrent(m_hdc, m_tempCtx))
        return false;

    // WGL extension resolution requires the temporary context to be current.
    GlBootstrapSlots slots;
    if (!resolveBootstrapEntries(slots) || !hasCreateContextExtension())
        return false;

    const int attribs[] = {
        kWglContextMajorVersionArb, major,
        kWglContextMinorVersionArb, minor,
        kWglContextProfileMaskArb, kWglContextCoreProfileBitArb,
        kWglContextFlagsArb, 0,
        0, 0,
    };
    m_coreCtx = m_createContextAttribs(m_hdc, nullptr, attribs);
    if (m_coreCtx == nullptr || !makeCurrent(m_hdc, m_coreCtx))
        return false;

    if (m_tempCtx != nullptr) {
        wglDeleteContext(m_tempCtx);
        m_tempCtx = nullptr;
    }
    err = CtRhiError::kOk;
    return true;
}

bool CtGlPlatformWin32::isCurrent() const noexcept {
    return m_coreCtx != nullptr && ::wglGetCurrentContext() == m_coreCtx;
}

bool CtGlPlatformWin32::makeCurrent(GlDrawable drawable,
                                    GlContext context) noexcept {
    return ::wglMakeCurrent(static_cast<HDC>(drawable),
                            static_cast<HGLRC>(context)) != FALSE;
}

GlContext CtGlPlatformWin32::context() const noexcept {
    return static_cast<GlContext>(m_coreCtx);
}

GlContext CtGlPlatformWin32::getCurrentContext() const noexcept {
    return static_cast<GlContext>(::wglGetCurrentContext());
}

GlDrawable CtGlPlatformWin32::currentDrawable() const noexcept {
    return static_cast<GlDrawable>(::wglGetCurrentDC());
}

GlDrawable CtGlPlatformWin32::offscreenDrawable() const noexcept {
    return static_cast<GlDrawable>(m_hdc);
}

void CtGlPlatformWin32::resetCurrent() noexcept {
    if (m_hdc != nullptr && ::wglGetCurrentContext() != nullptr)
        ::wglMakeCurrent(m_hdc, nullptr);
}

void CtGlPlatformWin32::destroyContext() noexcept {
    if (m_coreCtx != nullptr) {
        ::wglDeleteContext(m_coreCtx);
        m_coreCtx = nullptr;
    }
    if (m_tempCtx != nullptr) {
        ::wglDeleteContext(m_tempCtx);
        m_tempCtx = nullptr;
    }
    if (m_hdc != nullptr) {
        ::ReleaseDC(m_hwnd, m_hdc);
        m_hdc = nullptr;
    }
    if (m_hwnd != nullptr) {
        ::DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
}

} // namespace crisp::rhi::gl::win32

#endif // CRISP_RHI_OPENGL
