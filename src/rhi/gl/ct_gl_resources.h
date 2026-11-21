#pragma once

// ct_gl_resources.h - GL resource wrappers (RHI4, doc section 7.1).
// Caller-owned, with a shared liveness token + current-context check so a
// resource that outlives its device degrades to a no-op delete instead of UB.

#ifdef CRISP_RHI_OPENGL

#include <cstdint>
#include <memory>

#include "ct_render_device.h" // CtRhiTexture / CtRhiBuffer / CtRhiPipeline
#include "ct_gl_api.h"        // CtGlApi

namespace crisp::rhi {

class CtRenderDeviceGl;
namespace gl {
class CtGlContext; ///< forward: isCurrent() query only
}

using CtGlAliveToken = std::shared_ptr<bool>;

/// GL texture. Owned by the CALLER (unique_ptr from createTexture).
class CtGlTexture final : public CtRhiTexture {
public:
    CtGlTexture(const CtRhiTextureDesc& d, std::uint32_t name,
                const gl::CtGlApi* api, CtGlAliveToken alive,
                const gl::CtGlContext* ctx,
                const CtRenderDeviceGl* owner) noexcept;
    ~CtGlTexture() override;

    const CtRhiTextureDesc& desc() const noexcept override { return m_desc; }
    std::uint32_t name() const noexcept { return m_name; }
    /// Identity ONLY (never dereferenced): lets the device reject a texture
    /// created by another context.
    const CtRenderDeviceGl* owner() const noexcept { return m_owner; }

private:
    CtRhiTextureDesc m_desc;
    std::uint32_t m_name = 0;
    const gl::CtGlApi* m_api = nullptr;
    CtGlAliveToken m_alive;
    const gl::CtGlContext* m_ctx = nullptr;
    const CtRenderDeviceGl* m_owner = nullptr;
};

/// GL buffer. Same destruction rules as CtGlTexture.
class CtGlBuffer final : public CtRhiBuffer {
public:
    CtGlBuffer(const CtRhiBufferDesc& d, std::uint32_t name,
               const gl::CtGlApi* api, CtGlAliveToken alive,
               const gl::CtGlContext* ctx,
               const CtRenderDeviceGl* owner) noexcept;
    ~CtGlBuffer() override;

    const CtRhiBufferDesc& desc() const noexcept override { return m_desc; }
    std::uint32_t name() const noexcept { return m_name; }
    const CtRenderDeviceGl* owner() const noexcept { return m_owner; }

private:
    CtRhiBufferDesc m_desc;
    std::uint32_t m_name = 0;
    const gl::CtGlApi* m_api = nullptr;
    CtGlAliveToken m_alive;
    const gl::CtGlContext* m_ctx = nullptr;
    const CtRenderDeviceGl* m_owner = nullptr;
};

/// Pipeline is a VALUE object: it holds no GL object. blend/scissor flags
/// are recorded for tests only; draw() ignores them (doc E17).
class CtGlPipeline final : public CtRhiPipeline {
public:
    CtGlPipeline(std::uint32_t program, bool textured, bool blend,
                 bool scissor) noexcept;
    std::uint32_t program() const noexcept { return m_program; }
    bool textured() const noexcept { return m_textured; }
    bool blendEnabled() const noexcept { return m_blend; }
    bool scissorEnabled() const noexcept { return m_scissor; }

private:
    std::uint32_t m_program = 0;
    bool m_textured = false;
    bool m_blend = false;
    bool m_scissor = false;
};

} // namespace crisp::rhi

#endif // CRISP_RHI_OPENGL
