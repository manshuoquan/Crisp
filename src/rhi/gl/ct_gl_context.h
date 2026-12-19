#pragma once

// ct_gl_context.h - platform-neutral GL context RAII (B1).
// The platform object owns the host-specific context and drawable handles;
// this class owns the platform and forwards state queries to it.

#ifdef CRISP_RHI_OPENGL

#include <memory>

#include "ct_rhi_types.h" // CtRhiError (enum class: no portable fwd decl)
#include "gl/ct_gl_platform.h"

namespace crisp::rhi::gl {

struct CtGlApi; ///< ct_gl_api.h (same class-key as the definition)

/// Owns the platform context for one GL device. Every create() failure path
/// leaves the object empty; the destructor rolls back in reverse order.
class CtGlContext {
public:
    /// Bootstrap the platform context and resolve the 49 GL entries into
    /// `api`. On failure returns false, clears all handles and sets `err`.
    /// nativeDisplay is forwarded unchanged to createOffscreenContext(); the
    /// 2-argument form stays source-compatible via the default argument.
    bool create(CtGlApi& api, CtRhiError& err,
                void* nativeDisplay = nullptr) noexcept;

    /// Equivalent to resetCurrent(); dispose(). The caller MUST delete its GL
    /// objects while the context is current.
    ~CtGlContext();

    CtGlContext() noexcept = default;
    CtGlContext(const CtGlContext&) = delete;
    CtGlContext& operator=(const CtGlContext&) = delete;

    /// Host services for surface and entry-point operations. Only valid after
    /// a successful create().
    CtGlPlatform& platform() noexcept { return *m_platform; }
    const CtGlPlatform& platform() const noexcept { return *m_platform; }

    /// True when THIS context is current on the calling thread.
    bool isCurrent() const noexcept;

    /// Make the context current when it is not (invariant I2).
    bool ensureCurrent() noexcept;

    /// Unbind the current context without destroying it.
    void resetCurrent() noexcept;

    /// Destroy the platform context and all host objects. Idempotent.
    void dispose() noexcept;

    bool valid() const noexcept { return m_valid; }

private:
    std::unique_ptr<CtGlPlatform> m_platform;
    bool m_valid = false;
};

} // namespace crisp::rhi::gl

#endif // CRISP_RHI_OPENGL
