// ct_gl_context.cpp - WGL bootstrap + teardown RAII (RHI4, doc section 3).

#include "ct_gl_context.h"

#ifdef CRISP_RHI_OPENGL

#include <cstring>

#include "ct_gl_api.h"
#include "ct_gl_loader.h"

namespace crisp::rhi::gl {
namespace {

constexpr wchar_t kHelperClassName[] = L"CRISP_RHI_GL_HELPER";

/// Register the process-wide helper class once. Never unregistered: a second
/// live device may still own a window built from it (doc section 3.6b).
bool ensureWindowClass() noexcept {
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

/// Fill every pixel-format field explicitly (section 3.4 trap 2); relying on
/// zero-value semantics is what makes nSize/dwFlags/cColorBits mistakes.
void fillPixelFormat(PIXELFORMATDESCRIPTOR& pfd) noexcept {
    std::memset(&pfd, 0, sizeof(pfd));
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cAlphaBits = 8;
    pfd.iLayerType = PFD_MAIN_PLANE;
    pfd.cDepthBits = 0; // we only ever render to an FBO
}

/// Steps 1-3: class, hidden window, DC + pixel format.
bool createWindowAndDc(HWND& hwnd, HDC& dc) noexcept {
    if (!ensureWindowClass())
        return false;
    hwnd = CreateWindowExW(0, kHelperClassName, L"crisp_rhi_gl", WS_POPUP, 0, 0,
                           16, 16, nullptr, nullptr, GetModuleHandleW(nullptr),
                           nullptr);
    if (hwnd == nullptr)
        return false;
    dc = GetDC(hwnd);
    if (dc == nullptr)
        return false;
    PIXELFORMATDESCRIPTOR pfd{};
    fillPixelFormat(pfd);
    const int format = ChoosePixelFormat(dc, &pfd);
    return format != 0 && SetPixelFormat(dc, format, &pfd) != FALSE;
}

/// True when the WGL extension string advertises ARB_create_context.
bool hasCreateContextExtension(const CtGlApi& api, HDC dc) noexcept {
    if (api.wglGetExtensionsStringARB == nullptr)
        return false;
    const char* exts = api.wglGetExtensionsStringARB(dc);
    return exts != nullptr && std::strstr(exts, "WGL_ARB_create_context") != nullptr;
}

} // namespace

bool CtGlContext::create(CtGlApi& api, CtRhiError& err) noexcept {
    err = CtRhiError::kDeviceCreationFailed;
    HMODULE module = GetModuleHandleW(L"opengl32.dll");
    if (module == nullptr)
        return false;

    if (!createWindowAndDc(m_hwnd, m_hdc))
        return false;

    // Step 4: temporary context, needed for wglGetProcAddress to work.
    m_tempCtx = wglCreateContext(m_hdc);
    if (m_tempCtx == nullptr || wglMakeCurrent(m_hdc, m_tempCtx) == FALSE)
        return false;

    // Step 5: resolve the two WGL extensions and verify the extension string.
    if (!glResolveWgl(api, module) || !hasCreateContextExtension(api, m_hdc))
        return false;

    // Step 6: request exactly 3.3 core (section 3.3).
    const int attribs[] = {
        kWglContextMajorVersionArb, 3,
        kWglContextMinorVersionArb, 3,
        kWglContextProfileMaskArb, kWglContextCoreProfileBitArb,
        kWglContextFlagsArb, 0,
        0, 0,
    };
    m_coreCtx = api.wglCreateContextAttribsARB(m_hdc, nullptr, attribs);
    if (m_coreCtx == nullptr)
        return false;

    // Step 7: make core current, drop temp so dispose() never deletes twice.
    if (wglMakeCurrent(m_hdc, m_coreCtx) == FALSE)
        return false;
    if (m_tempCtx != nullptr) {
        wglDeleteContext(m_tempCtx);
        m_tempCtx = nullptr;
    }
    err = CtRhiError::kOk;
    return true;
}

CtGlContext::~CtGlContext() {
    resetCurrent();
    dispose();
}

bool CtGlContext::isCurrent() const noexcept {
    return m_coreCtx != nullptr && wglGetCurrentContext() == m_coreCtx;
}

bool CtGlContext::ensureCurrent() noexcept {
    if (isCurrent())
        return true;
    if (m_hdc == nullptr || m_coreCtx == nullptr)
        return false;
    return wglMakeCurrent(m_hdc, m_coreCtx) != FALSE;
}

void CtGlContext::resetCurrent() noexcept {
    if (m_hdc != nullptr && wglGetCurrentContext() != nullptr)
        wglMakeCurrent(m_hdc, nullptr);
}

void CtGlContext::dispose() noexcept {
    if (m_coreCtx != nullptr) {
        wglDeleteContext(m_coreCtx);
        m_coreCtx = nullptr;
    }
    if (m_tempCtx != nullptr) {
        wglDeleteContext(m_tempCtx);
        m_tempCtx = nullptr;
    }
    if (m_hdc != nullptr) {
        ReleaseDC(m_hwnd, m_hdc);
        m_hdc = nullptr;
    }
    if (m_hwnd != nullptr) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
}

} // namespace crisp::rhi::gl

#endif // CRISP_RHI_OPENGL
