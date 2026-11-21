#pragma once

// ct_gl_api.h - minimal OpenGL declarations + the entry-point table
// (crisp::rhi::gl, RHI4).
//
// This file includes NOTHING from <GL/*>: the Windows SDK (MSVC CI) has only
// GL 1.1 headers and MinGW's gl.h cannot coexist with glcorearb.h. Types,
// constants and PFN signatures are declared here, in this namespace only,
// exactly as specified by docs/ui/12-rhi4-opengl-architecture.md section 4.
//
// The CtGlApi struct is an ABI mirror: member names intentionally have NO m_
// prefix so that grepping a GL symbol finds both its declaration and call
// site. This is the sole exemption, registered in docs/style-guide.md §7.

#ifdef CRISP_RHI_OPENGL

#include <cstddef>
#include <cstdint>
#include <windows.h>

namespace crisp::rhi::gl {

// --- calling convention ----------------------------------------------------
// On x86 Windows GL/WGL entry points are __stdcall; on x64 __stdcall is
// ignored (and triggers -Wignored-attributes), so the macro is empty there.
#if defined(_WIN64)
#  define CRISP_GL_CALL
#else
#  define CRISP_GL_CALL __stdcall
#endif

// --- minimal GL types ------------------------------------------------------
using GLenum = unsigned int;
using GLboolean = unsigned char;
using GLbitfield = unsigned int;
using GLvoid = void;
using GLbyte = signed char;
using GLshort = short;
using GLint = int;
using GLsizei = int;
using GLubyte = unsigned char;
using GLushort = unsigned short;
using GLuint = unsigned int;
using GLfloat = float;
using GLclampf = float;
using GLintptr = std::ptrdiff_t;
using GLsizeiptr = std::ptrdiff_t;
using GLchar = char;

// --- GL constants (only those used by this backend) ------------------------
// OpenGL 1.0/1.1 core.
inline constexpr GLenum kGlNoError = 0;
inline constexpr GLenum kGlInvalidEnum = 0x0500;
inline constexpr GLenum kGlInvalidValue = 0x0501;
inline constexpr GLenum kGlInvalidOperation = 0x0502;
inline constexpr GLenum kGlOutOfMemory = 0x0505;
inline constexpr GLenum kGlInvalidFramebufferOperation = 0x0506;
inline constexpr GLenum kGlFalse = 0;
inline constexpr GLenum kGlTrue = 1;

inline constexpr GLenum kGlDither = 0x0BD0;
inline constexpr GLenum kGlBlend = 0x0BE2;
inline constexpr GLenum kGlScissorTest = 0x0C11;
inline constexpr GLenum kGlCullFace = 0x0B44;
inline constexpr GLenum kGlDepthTest = 0x0B71;
inline constexpr GLenum kGlStencilTest = 0x0B90;
inline constexpr GLenum kGlColorLogicOp = 0x0BF2;
inline constexpr GLenum kGlMultisample = 0x809D;
inline constexpr GLenum kGlSampleAlphaToCoverage = 0x809E;
inline constexpr GLenum kGlRasterizerDiscard = 0x8C89;
inline constexpr GLenum kGlFramebufferSrgb = 0x8DB9;

inline constexpr GLenum kGlZero = 0;
inline constexpr GLenum kGlOne = 1;
inline constexpr GLenum kGlOneMinusSrcAlpha = 0x0303;

inline constexpr GLenum kGlUnpackRowLength = 0x0CF2;
inline constexpr GLenum kGlUnpackAlignment = 0x0CF5;
inline constexpr GLenum kGlPackAlignment = 0x0D05;

inline constexpr GLenum kGlArrayBuffer = 0x8892;
inline constexpr GLenum kGlStreamDraw = 0x88E0;
inline constexpr GLenum kGlStaticDraw = 0x88E4;

inline constexpr GLenum kGlTriangles = 0x0004;
inline constexpr GLenum kGlUnsignedByte = 0x1401;
inline constexpr GLenum kGlFloat = 0x1406;

inline constexpr GLenum kGlRed = 0x1903;
inline constexpr GLenum kGlRgba = 0x1908;
inline constexpr GLenum kGlR8 = 0x8229;
inline constexpr GLenum kGlRgba8 = 0x8058;

inline constexpr GLenum kGlTexture2D = 0x0DE1;
inline constexpr GLenum kGlTextureMinFilter = 0x2801;
inline constexpr GLenum kGlTextureMagFilter = 0x2800;
inline constexpr GLenum kGlTextureWrapS = 0x2802;
inline constexpr GLenum kGlTextureWrapT = 0x2803;
inline constexpr GLenum kGlNearest = 0x2600;
inline constexpr GLenum kGlClampToEdge = 0x812F;
inline constexpr GLenum kGlTexture0 = 0x84C0;

inline constexpr GLenum kGlFramebuffer = 0x8D40;
inline constexpr GLenum kGlColorAttachment0 = 0x8CE0;
inline constexpr GLenum kGlFramebufferComplete = 0x8CD5;
inline constexpr GLenum kGlFramebufferBinding = 0x8CA6;

// OpenGL 2.0/3.x.
inline constexpr GLenum kGlVertexShader = 0x8B31;
inline constexpr GLenum kGlFragmentShader = 0x8B30;
inline constexpr GLenum kGlCompileStatus = 0x8B81;
inline constexpr GLenum kGlLinkStatus = 0x8B82;
inline constexpr GLenum kGlInfoLogLength = 0x8B84;
inline constexpr GLenum kGlVersion = 0x1F02;
inline constexpr GLenum kGlRenderer = 0x1F01;
inline constexpr GLenum kGlMaxTextureSize = 0x0D33;

// WGL_ARB_create_context.
inline constexpr int kWglContextMajorVersionArb = 0x2091;
inline constexpr int kWglContextMinorVersionArb = 0x2092;
inline constexpr int kWglContextFlagsArb = 0x2094;
inline constexpr int kWglContextProfileMaskArb = 0x9126;
inline constexpr int kWglContextCoreProfileBitArb = 0x00000001;

// --- function pointer types (49 GL + 2 WGL extensions) ---------------------
using PFN_glGetString = const GLchar*(CRISP_GL_CALL*)(GLenum);
using PFN_glGetIntegerv = void(CRISP_GL_CALL*)(GLenum, GLint*);
using PFN_glGetError = GLenum(CRISP_GL_CALL*)();
using PFN_glEnable = void(CRISP_GL_CALL*)(GLenum);
using PFN_glDisable = void(CRISP_GL_CALL*)(GLenum);
using PFN_glViewport = void(CRISP_GL_CALL*)(GLint, GLint, GLsizei, GLsizei);
using PFN_glScissor = void(CRISP_GL_CALL*)(GLint, GLint, GLsizei, GLsizei);
using PFN_glDrawArrays = void(CRISP_GL_CALL*)(GLenum, GLint, GLsizei);
using PFN_glReadPixels = void(CRISP_GL_CALL*)(GLint, GLint, GLsizei, GLsizei,
                                              GLenum, GLenum, GLvoid*);
using PFN_glPixelStorei = void(CRISP_GL_CALL*)(GLenum, GLint);
using PFN_glBlendFunc = void(CRISP_GL_CALL*)(GLenum, GLenum);
using PFN_glGenTextures = void(CRISP_GL_CALL*)(GLsizei, GLuint*);
using PFN_glBindTexture = void(CRISP_GL_CALL*)(GLenum, GLuint);
using PFN_glDeleteTextures = void(CRISP_GL_CALL*)(GLsizei, const GLuint*);
using PFN_glTexImage2D = void(CRISP_GL_CALL*)(GLenum, GLint, GLint, GLsizei,
                                              GLsizei, GLint, GLenum, GLenum,
                                              const GLvoid*);
using PFN_glTexSubImage2D = void(CRISP_GL_CALL*)(GLenum, GLint, GLint, GLint,
                                                 GLsizei, GLsizei, GLenum,
                                                 GLenum, const GLvoid*);
using PFN_glTexParameteri = void(CRISP_GL_CALL*)(GLenum, GLenum, GLint);
using PFN_glActiveTexture = void(CRISP_GL_CALL*)(GLenum);
using PFN_glGenBuffers = void(CRISP_GL_CALL*)(GLsizei, GLuint*);
using PFN_glBindBuffer = void(CRISP_GL_CALL*)(GLenum, GLuint);
using PFN_glBufferData = void(CRISP_GL_CALL*)(GLenum, GLsizeiptr, const GLvoid*,
                                              GLenum);
using PFN_glBufferSubData = void(CRISP_GL_CALL*)(GLenum, GLintptr, GLsizeiptr,
                                                 const GLvoid*);
using PFN_glDeleteBuffers = void(CRISP_GL_CALL*)(GLsizei, const GLuint*);
using PFN_glGenVertexArrays = void(CRISP_GL_CALL*)(GLsizei, GLuint*);
using PFN_glBindVertexArray = void(CRISP_GL_CALL*)(GLuint);
using PFN_glDeleteVertexArrays = void(CRISP_GL_CALL*)(GLsizei, const GLuint*);
using PFN_glEnableVertexAttribArray = void(CRISP_GL_CALL*)(GLuint);
using PFN_glVertexAttribPointer = void(CRISP_GL_CALL*)(GLuint, GLint, GLenum,
                                                       GLboolean, GLsizei,
                                                       const GLvoid*);
using PFN_glCreateShader = GLuint(CRISP_GL_CALL*)(GLenum);
using PFN_glShaderSource = void(CRISP_GL_CALL*)(GLuint, GLsizei,
                                                const GLchar* const*,
                                                const GLint*);
using PFN_glCompileShader = void(CRISP_GL_CALL*)(GLuint);
using PFN_glGetShaderiv = void(CRISP_GL_CALL*)(GLuint, GLenum, GLint*);
using PFN_glGetShaderInfoLog = void(CRISP_GL_CALL*)(GLuint, GLsizei, GLsizei*,
                                                    GLchar*);
using PFN_glCreateProgram = GLuint(CRISP_GL_CALL*)();
using PFN_glAttachShader = void(CRISP_GL_CALL*)(GLuint, GLuint);
using PFN_glLinkProgram = void(CRISP_GL_CALL*)(GLuint);
using PFN_glGetProgramiv = void(CRISP_GL_CALL*)(GLuint, GLenum, GLint*);
using PFN_glGetProgramInfoLog = void(CRISP_GL_CALL*)(GLuint, GLsizei, GLsizei*,
                                                     GLchar*);
using PFN_glUseProgram = void(CRISP_GL_CALL*)(GLuint);
using PFN_glDeleteShader = void(CRISP_GL_CALL*)(GLuint);
using PFN_glDeleteProgram = void(CRISP_GL_CALL*)(GLuint);
using PFN_glGetUniformLocation = GLint(CRISP_GL_CALL*)(GLuint, const GLchar*);
using PFN_glUniform1i = void(CRISP_GL_CALL*)(GLint, GLint);
using PFN_glUniform2f = void(CRISP_GL_CALL*)(GLint, GLfloat, GLfloat);
using PFN_glGenFramebuffers = void(CRISP_GL_CALL*)(GLsizei, GLuint*);
using PFN_glBindFramebuffer = void(CRISP_GL_CALL*)(GLenum, GLuint);
using PFN_glFramebufferTexture2D = void(CRISP_GL_CALL*)(GLenum, GLenum, GLenum,
                                                        GLuint, GLint);
using PFN_glCheckFramebufferStatus = GLenum(CRISP_GL_CALL*)(GLenum);
using PFN_glDeleteFramebuffers = void(CRISP_GL_CALL*)(GLsizei, const GLuint*);

using PFN_wglGetExtensionsStringARB = const char*(CRISP_GL_CALL*)(HDC);
using PFN_wglCreateContextAttribsARB = HGLRC(CRISP_GL_CALL*)(HDC, HGLRC,
                                                              const int*);

/// Minimal GL entry-point table. An ABI mirror of OpenGL outside the project
/// (section 4.4); the m_ prefix is waived HERE ONLY. Holds POINTERS ONLY.
struct CtGlApi {
    PFN_glGetString glGetString = nullptr;
    PFN_glGetIntegerv glGetIntegerv = nullptr;
    PFN_glGetError glGetError = nullptr;
    PFN_glEnable glEnable = nullptr;
    PFN_glDisable glDisable = nullptr;
    PFN_glViewport glViewport = nullptr;
    PFN_glScissor glScissor = nullptr;
    PFN_glDrawArrays glDrawArrays = nullptr;
    PFN_glReadPixels glReadPixels = nullptr;
    PFN_glPixelStorei glPixelStorei = nullptr;
    PFN_glBlendFunc glBlendFunc = nullptr;
    PFN_glGenTextures glGenTextures = nullptr;
    PFN_glBindTexture glBindTexture = nullptr;
    PFN_glDeleteTextures glDeleteTextures = nullptr;
    PFN_glTexImage2D glTexImage2D = nullptr;
    PFN_glTexSubImage2D glTexSubImage2D = nullptr;
    PFN_glTexParameteri glTexParameteri = nullptr;
    PFN_glActiveTexture glActiveTexture = nullptr;
    PFN_glGenBuffers glGenBuffers = nullptr;
    PFN_glBindBuffer glBindBuffer = nullptr;
    PFN_glBufferData glBufferData = nullptr;
    PFN_glBufferSubData glBufferSubData = nullptr;
    PFN_glDeleteBuffers glDeleteBuffers = nullptr;
    PFN_glGenVertexArrays glGenVertexArrays = nullptr;
    PFN_glBindVertexArray glBindVertexArray = nullptr;
    PFN_glDeleteVertexArrays glDeleteVertexArrays = nullptr;
    PFN_glEnableVertexAttribArray glEnableVertexAttribArray = nullptr;
    PFN_glVertexAttribPointer glVertexAttribPointer = nullptr;
    PFN_glCreateShader glCreateShader = nullptr;
    PFN_glShaderSource glShaderSource = nullptr;
    PFN_glCompileShader glCompileShader = nullptr;
    PFN_glGetShaderiv glGetShaderiv = nullptr;
    PFN_glGetShaderInfoLog glGetShaderInfoLog = nullptr;
    PFN_glCreateProgram glCreateProgram = nullptr;
    PFN_glAttachShader glAttachShader = nullptr;
    PFN_glLinkProgram glLinkProgram = nullptr;
    PFN_glGetProgramiv glGetProgramiv = nullptr;
    PFN_glGetProgramInfoLog glGetProgramInfoLog = nullptr;
    PFN_glUseProgram glUseProgram = nullptr;
    PFN_glDeleteShader glDeleteShader = nullptr;
    PFN_glDeleteProgram glDeleteProgram = nullptr;
    PFN_glGetUniformLocation glGetUniformLocation = nullptr;
    PFN_glUniform1i glUniform1i = nullptr;
    PFN_glUniform2f glUniform2f = nullptr;
    PFN_glGenFramebuffers glGenFramebuffers = nullptr;
    PFN_glBindFramebuffer glBindFramebuffer = nullptr;
    PFN_glFramebufferTexture2D glFramebufferTexture2D = nullptr;
    PFN_glCheckFramebufferStatus glCheckFramebufferStatus = nullptr;
    PFN_glDeleteFramebuffers glDeleteFramebuffers = nullptr;

    PFN_wglGetExtensionsStringARB wglGetExtensionsStringARB = nullptr;
    PFN_wglCreateContextAttribsARB wglCreateContextAttribsARB = nullptr;

    /// True when every GL entry above was resolved by a successful resolve.
    bool complete() const noexcept;
};

} // namespace crisp::rhi::gl

#endif // CRISP_RHI_OPENGL
