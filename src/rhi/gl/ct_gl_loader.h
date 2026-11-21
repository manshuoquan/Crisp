#pragma once

// ct_gl_loader.h - entry-point resolution and bootstrap diagnostics
// (crisp::rhi::gl, RHI4). Free functions on purpose: the CtGlApi ABI mirror
// holds pointers only, resolution behaviour lives here (doc section 4.4).

#ifdef CRISP_RHI_OPENGL

namespace crisp::rhi::gl {

struct CtGlApi; ///< ct_gl_api.h

/// Resolve the 2 WGL extension entries. Requires a TEMPORARY current context
/// (bootstrap step 5). On failure returns false, records the first missing
/// name in the module-level diagnostics and leaves `api` partially filled.
bool glResolveWgl(CtGlApi& api, void* opengl32Module) noexcept;

/// Resolve the 49 GL entries. Requires a current >=3.3 core context (step 8).
/// Same failure reporting as glResolveWgl().
bool glResolve(CtGlApi& api, void* opengl32Module) noexcept;

// --- bootstrap diagnostics -------------------------------------------------
// Module-level: a FAILED create() has no device object to query. Written only
// during bootstrap; read best-effort afterwards. Static buffers, no heap.

/// First unresolved entry name of the last bootstrap, or nullptr.
const char* bootDiagMissingEntry() noexcept;
/// Last GLSL compile / program link log of the last bootstrap, or nullptr.
const char* bootDiagShaderLog() noexcept;
/// Store a shader/program log (bounded copy into the static buffer).
void bootDiagSetShaderLog(const char* log) noexcept;
/// Clean baseline for tests (also used before each bootstrap).
void bootDiagClear() noexcept;

} // namespace crisp::rhi::gl

#endif // CRISP_RHI_OPENGL
