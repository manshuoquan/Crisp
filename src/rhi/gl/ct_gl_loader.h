#pragma once

// ct_gl_loader.h - entry-point resolution and bootstrap diagnostics
// (crisp::rhi::gl, RHI4). Free functions on purpose: the CtGlApi ABI mirror
// holds pointers only, resolution behaviour lives here (doc section 4.4).

#ifdef CRISP_RHI_OPENGL

namespace crisp::rhi::gl {

struct CtGlApi;  ///< ct_gl_api.h
class CtGlPlatform; ///< ct_gl_platform.h

/// Resolve the 49 GL entries through the platform's entry resolver. Requires a
/// current >=3.3 core context. A null entry is recorded in boot diagnostics.
bool glResolve(CtGlApi& api, CtGlPlatform& platform) noexcept;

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
/// Record an unresolved platform entry name (bounded copy, first wins).
void bootDiagRecordMissing(const char* name) noexcept;

} // namespace crisp::rhi::gl

#endif // CRISP_RHI_OPENGL
