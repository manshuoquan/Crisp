#pragma once

// ct_gl_shaders.h - built-in GLSL 330 core sources (RHI4, doc section 6.4).
// Embedded string constants: no file IO, no code generation.

#ifdef CRISP_RHI_OPENGL

namespace crisp::rhi::gl {

/// Solid path. Projection ndc.y = 2*y/h - 1 makes UI y == GL window y, so
/// glScissor needs no conversion and readback rows are already top-first.
inline constexpr char kSolidVertexShader[] =
    "#version 330 core\n"
    "layout(location = 0) in vec2 aPos;\n"
    "layout(location = 1) in vec2 aUv;\n"
    "layout(location = 2) in vec4 aColor;\n"
    "uniform vec2 viewportSize;\n"
    "out vec4 vColor;\n"
    "void main() {\n"
    "  gl_Position = vec4(2.0 * aPos.x / viewportSize.x - 1.0,\n"
    "                     2.0 * aPos.y / viewportSize.y - 1.0,\n"
    "                     0.0, 1.0);\n"
    "  vColor = aColor;\n"
    "}\n";

inline constexpr char kSolidFragmentShader[] =
    "#version 330 core\n"
    "in vec4 vColor;\n"
    "out vec4 outColor;\n"
    "void main() { outColor = vColor; }\n";

/// Glyph path: R8 sampling returns (cov,0,0,1), so the coverage is .r
/// (taking .a would be a constant 1.0 -> solid block; doc E9).
inline constexpr char kTexturedVertexShader[] =
    "#version 330 core\n"
    "layout(location = 0) in vec2 aPos;\n"
    "layout(location = 1) in vec2 aUv;\n"
    "layout(location = 2) in vec4 aColor;\n"
    "uniform vec2 viewportSize;\n"
    "out vec4 vColor;\n"
    "out vec2 vUv;\n"
    "void main() {\n"
    "  gl_Position = vec4(2.0 * aPos.x / viewportSize.x - 1.0,\n"
    "                     2.0 * aPos.y / viewportSize.y - 1.0,\n"
    "                     0.0, 1.0);\n"
    "  vColor = aColor;\n"
    "  vUv = aUv;\n"
    "}\n";

inline constexpr char kTexturedFragmentShader[] =
    "#version 330 core\n"
    "in vec4 vColor;\n"
    "in vec2 vUv;\n"
    "uniform sampler2D atlas;\n"
    "out vec4 outColor;\n"
    "void main() {\n"
    "  float cov = texture(atlas, vUv).r;\n"
    "  outColor = vec4(vColor.rgb * cov, vColor.a * cov);\n"
    "}\n";

// --- RHI5 window-present shaders (doc 13 section 3.2) ----------------------
// Present quad uses NORMALIZED positions (0..1), so it never needs rebuilding
// on window resize. Its VS has NO viewportSize uniform (each program's uniforms
// are independent); glViewport still maps NDC -1..1 onto the window.
inline constexpr char kPresentVertexShader[] =
    "#version 330 core\n"
    "layout(location = 0) in vec2 aPos;\n"
    "layout(location = 1) in vec2 aUv;\n"
    "out vec2 vUv;\n"
    "void main() {\n"
    "  gl_Position = vec4(2.0 * aPos.x - 1.0, 2.0 * aPos.y - 1.0,\n"
    "                     0.0, 1.0);\n"
    "  vUv = aUv;\n"
    "}\n";

// Flips RHI4's whole-image mirror: FBO v=0 holds UI top (doc 12 section 6.1),
// screen top has vUv.y=1, so sampling 1-vUv.y=0 yields UI top at screen top.
// DO NOT change 1-v to v (review-verified direction).
inline constexpr char kPresentFragmentShader[] =
    "#version 330 core\n"
    "in vec2 vUv;\n"
    "uniform sampler2D src;\n"
    "out vec4 outColor;\n"
    "void main() { outColor = texture(src, vec2(vUv.x, 1.0 - vUv.y)); }\n";

} // namespace crisp::rhi::gl

#endif // CRISP_RHI_OPENGL
