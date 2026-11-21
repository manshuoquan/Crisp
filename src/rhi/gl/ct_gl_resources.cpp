// ct_gl_resources.cpp - GL resource wrapper teardown (RHI4, doc section 7).

#include "ct_gl_resources.h"

#ifdef CRISP_RHI_OPENGL

#include "ct_gl_context.h"

namespace crisp::rhi {

CtGlTexture::CtGlTexture(const CtRhiTextureDesc& d, std::uint32_t name,
                         const gl::CtGlApi* api, CtGlAliveToken alive,
                         const gl::CtGlContext* ctx,
                         const CtRenderDeviceGl* owner) noexcept
    : m_desc(d), m_name(name), m_api(api), m_alive(std::move(alive)),
      m_ctx(ctx), m_owner(owner) {}

CtGlTexture::~CtGlTexture() {
    if (m_api != nullptr && m_name != 0 && m_alive && *m_alive &&
        m_ctx != nullptr && m_ctx->isCurrent()) {
        m_api->glDeleteTextures(1, &m_name);
    }
}

CtGlBuffer::CtGlBuffer(const CtRhiBufferDesc& d, std::uint32_t name,
                       const gl::CtGlApi* api, CtGlAliveToken alive,
                       const gl::CtGlContext* ctx,
                       const CtRenderDeviceGl* owner) noexcept
    : m_desc(d), m_name(name), m_api(api), m_alive(std::move(alive)),
      m_ctx(ctx), m_owner(owner) {}

CtGlBuffer::~CtGlBuffer() {
    if (m_api != nullptr && m_name != 0 && m_alive && *m_alive &&
        m_ctx != nullptr && m_ctx->isCurrent()) {
        m_api->glDeleteBuffers(1, &m_name);
    }
}

CtGlPipeline::CtGlPipeline(std::uint32_t program, bool textured, bool blend,
                           bool scissor) noexcept
    : m_program(program), m_textured(textured), m_blend(blend),
      m_scissor(scissor) {}

} // namespace crisp::rhi

#endif // CRISP_RHI_OPENGL
