// ct_gl_context.cpp - platform-neutral context forwarding (B1).

#include "ct_gl_context.h"

#ifdef CRISP_RHI_OPENGL

#include "ct_gl_api.h"
#include "ct_gl_loader.h"

namespace crisp::rhi::gl {

bool CtGlContext::create(CtGlApi& api, CtRhiError& err,
                         void* nativeDisplay) noexcept {
    m_valid = false;
    m_platform = createGlPlatform();
    if (!m_platform) {
        err = CtRhiError::kOutOfDeviceMemory;
        return false;
    }
    if (!m_platform->createOffscreenContext(3, 3, err, nativeDisplay))
        return false;
    if (!glResolve(api, *m_platform)) {
        err = CtRhiError::kDeviceCreationFailed;
        return false;
    }
    m_valid = true;
    return true;
}

CtGlContext::~CtGlContext() {
    resetCurrent();
    dispose();
}

bool CtGlContext::isCurrent() const noexcept {
    return m_valid && m_platform != nullptr && m_platform->isCurrent();
}

bool CtGlContext::ensureCurrent() noexcept {
    if (isCurrent())
        return true;
    if (!m_valid || m_platform == nullptr)
        return false;
    return m_platform->makeCurrent(m_platform->offscreenDrawable(),
                                   m_platform->context());
}

void CtGlContext::resetCurrent() noexcept {
    if (m_platform != nullptr)
        m_platform->resetCurrent();
}

void CtGlContext::dispose() noexcept {
    if (m_platform != nullptr)
        m_platform->destroyContext();
    m_valid = false;
}

} // namespace crisp::rhi::gl

#endif // CRISP_RHI_OPENGL
