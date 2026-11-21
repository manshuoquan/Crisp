#pragma once

// ct_gl_context.h - hidden-helper-window + WGL context RAII (RHI4).
// Owns the CONTEXT, never the GL objects (those belong to the device).

#ifdef CRISP_RHI_OPENGL

#include <windows.h>

#include "ct_rhi_types.h" // CtRhiError (enum class: no portable fwd decl)

namespace crisp::rhi::gl {

struct CtGlApi; ///< ct_gl_api.h (same class-key as the definition)

/// Owns the hidden helper window, its DC, and the temporary + core GL
/// contexts. Every create() failure path simply returns; this object rolls
/// back whatever it already acquired (doc section 3.6, reverse order).
class CtGlContext {
public:
    /// Bootstrap steps 1-7. On failure returns false with all handles null
    /// (fully rolled back by this object's destructor) and sets `err`.
    /// `api` must outlive the call: steps 5-6 resolve its two WGL pointers.
    bool create(CtGlApi& api, CtRhiError& err) noexcept;

    /// Equivalent to resetCurrent(); dispose(); - section 3.5 steps 4-5.
    /// The caller MUST have deleted its GL objects while core was current.
    ~CtGlContext();

    CtGlContext() noexcept = default;
    CtGlContext(const CtGlContext&) = delete;
    CtGlContext& operator=(const CtGlContext&) = delete;

    HDC dc() const noexcept { return m_hdc; }
    /// The core HGLRC, exposed ONLY so RHI5 can rebind it to the borrowed
    /// window DC (wglMakeCurrent). The RHI never deletes it (RAII owns it).
    HGLRC coreContext() const noexcept { return m_coreCtx; }

    /// True when THIS context is bound to the calling thread (compares
    /// wglGetCurrentContext() against m_coreCtx - the only reliable test).
    bool isCurrent() const noexcept;

    /// Make the core context current when it is not (invariant I2).
    /// False when the context is gone.
    bool ensureCurrent() noexcept;

    /// wglMakeCurrent(dc, nullptr). No-op when unbound / no handles.
    void resetCurrent() noexcept;

    /// Delete core -> delete temp -> ReleaseDC -> DestroyWindow. Each step
    /// nulls its handle, so this is idempotent. Never touches GL objects.
    void dispose() noexcept;

    bool valid() const noexcept {
        return m_hwnd != nullptr && m_coreCtx != nullptr;
    }

private:
    HWND m_hwnd = nullptr;
    HDC m_hdc = nullptr;
    HGLRC m_tempCtx = nullptr;
    HGLRC m_coreCtx = nullptr;
};

} // namespace crisp::rhi::gl

#endif // CRISP_RHI_OPENGL
