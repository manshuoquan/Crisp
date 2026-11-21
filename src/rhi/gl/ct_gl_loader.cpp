// ct_gl_loader.cpp - entry-point resolution + bootstrap diagnostics (RHI4).

#include "ct_gl_loader.h"

#ifdef CRISP_RHI_OPENGL

#include <cstdio>
#include <cstring>

#include <windows.h>

#include "ct_gl_api.h"

namespace crisp::rhi::gl {
namespace {

constexpr std::size_t kDiagBufferSize = 1024;
char s_missingEntry[kDiagBufferSize] = {};
char s_shaderLog[kDiagBufferSize] = {};

void recordMissing(const char* name) noexcept {
    if (s_missingEntry[0] == '\0' && name != nullptr) {
        std::strncpy(s_missingEntry, name, kDiagBufferSize - 1);
        s_missingEntry[kDiagBufferSize - 1] = '\0';
    }
}

/// Reject the non-pointer sentinels (1/2/3/-1) some ICDs return for missing
/// entries, then fall back to the DLL export (needed for GL 1.1 names).
void* resolveEntry(HMODULE module, const char* name) noexcept {
    if (module == nullptr || name == nullptr)
        return nullptr;
    // wglGetProcAddress is a plain opengl32 export (declared by windows.h).
    void* p = reinterpret_cast<void*>(::wglGetProcAddress(name));
    if (p == nullptr || p == reinterpret_cast<void*>(1) ||
        p == reinterpret_cast<void*>(2) || p == reinterpret_cast<void*>(3) ||
        p == reinterpret_cast<void*>(-1)) {
        p = reinterpret_cast<void*>(::GetProcAddress(module, name));
    }
    if (p == nullptr)
        recordMissing(name);
    return p;
}

template <typename Pfn>
void loadGl(Pfn& slot, HMODULE module, const char* name) noexcept {
    // void* -> typed PFN: Win32 GetProcAddress/wglGetProcAddress return void*
    // by API contract; the exact signature is declared in ct_gl_api.h.
    slot = reinterpret_cast<Pfn>(resolveEntry(module, name));
}

} // namespace

bool CtGlApi::complete() const noexcept {
    return glGetString != nullptr && glGetIntegerv != nullptr &&
           glGetError != nullptr && glEnable != nullptr &&
           glDisable != nullptr && glViewport != nullptr &&
           glScissor != nullptr && glDrawArrays != nullptr &&
           glReadPixels != nullptr && glPixelStorei != nullptr &&
           glBlendFunc != nullptr && glGenTextures != nullptr &&
           glBindTexture != nullptr && glDeleteTextures != nullptr &&
           glTexImage2D != nullptr && glTexSubImage2D != nullptr &&
           glTexParameteri != nullptr && glActiveTexture != nullptr &&
           glGenBuffers != nullptr && glBindBuffer != nullptr &&
           glBufferData != nullptr && glBufferSubData != nullptr &&
           glDeleteBuffers != nullptr && glGenVertexArrays != nullptr &&
           glBindVertexArray != nullptr && glDeleteVertexArrays != nullptr &&
           glEnableVertexAttribArray != nullptr &&
           glVertexAttribPointer != nullptr && glCreateShader != nullptr &&
           glShaderSource != nullptr && glCompileShader != nullptr &&
           glGetShaderiv != nullptr && glGetShaderInfoLog != nullptr &&
           glCreateProgram != nullptr && glAttachShader != nullptr &&
           glLinkProgram != nullptr && glGetProgramiv != nullptr &&
           glGetProgramInfoLog != nullptr && glUseProgram != nullptr &&
           glDeleteShader != nullptr && glDeleteProgram != nullptr &&
           glGetUniformLocation != nullptr && glUniform1i != nullptr &&
           glUniform2f != nullptr && glGenFramebuffers != nullptr &&
           glBindFramebuffer != nullptr && glFramebufferTexture2D != nullptr &&
           glCheckFramebufferStatus != nullptr &&
           glDeleteFramebuffers != nullptr;
}

bool glResolveWgl(CtGlApi& api, void* opengl32Module) noexcept {
    HMODULE module = reinterpret_cast<HMODULE>(opengl32Module);
    api.wglGetExtensionsStringARB = reinterpret_cast<PFN_wglGetExtensionsStringARB>(
        resolveEntry(module, "wglGetExtensionsStringARB"));
    api.wglCreateContextAttribsARB =
        reinterpret_cast<PFN_wglCreateContextAttribsARB>(
            resolveEntry(module, "wglCreateContextAttribsARB"));
    return api.wglGetExtensionsStringARB != nullptr &&
           api.wglCreateContextAttribsARB != nullptr;
}

bool glResolve(CtGlApi& api, void* opengl32Module) noexcept {
    HMODULE module = reinterpret_cast<HMODULE>(opengl32Module);
    // 49 GL entries, section 4.2 order. Every slot is validated non-null by
    // resolveEntry()/complete(); no lazy resolution in the hot path.
    loadGl(api.glGetString, module, "glGetString");
    loadGl(api.glGetIntegerv, module, "glGetIntegerv");
    loadGl(api.glGetError, module, "glGetError");
    loadGl(api.glEnable, module, "glEnable");
    loadGl(api.glDisable, module, "glDisable");
    loadGl(api.glViewport, module, "glViewport");
    loadGl(api.glScissor, module, "glScissor");
    loadGl(api.glDrawArrays, module, "glDrawArrays");
    loadGl(api.glReadPixels, module, "glReadPixels");
    loadGl(api.glPixelStorei, module, "glPixelStorei");
    loadGl(api.glBlendFunc, module, "glBlendFunc");
    loadGl(api.glGenTextures, module, "glGenTextures");
    loadGl(api.glBindTexture, module, "glBindTexture");
    loadGl(api.glDeleteTextures, module, "glDeleteTextures");
    loadGl(api.glTexImage2D, module, "glTexImage2D");
    loadGl(api.glTexSubImage2D, module, "glTexSubImage2D");
    loadGl(api.glTexParameteri, module, "glTexParameteri");
    loadGl(api.glActiveTexture, module, "glActiveTexture");
    loadGl(api.glGenBuffers, module, "glGenBuffers");
    loadGl(api.glBindBuffer, module, "glBindBuffer");
    loadGl(api.glBufferData, module, "glBufferData");
    loadGl(api.glBufferSubData, module, "glBufferSubData");
    loadGl(api.glDeleteBuffers, module, "glDeleteBuffers");
    loadGl(api.glGenVertexArrays, module, "glGenVertexArrays");
    loadGl(api.glBindVertexArray, module, "glBindVertexArray");
    loadGl(api.glDeleteVertexArrays, module, "glDeleteVertexArrays");
    loadGl(api.glEnableVertexAttribArray, module, "glEnableVertexAttribArray");
    loadGl(api.glVertexAttribPointer, module, "glVertexAttribPointer");
    loadGl(api.glCreateShader, module, "glCreateShader");
    loadGl(api.glShaderSource, module, "glShaderSource");
    loadGl(api.glCompileShader, module, "glCompileShader");
    loadGl(api.glGetShaderiv, module, "glGetShaderiv");
    loadGl(api.glGetShaderInfoLog, module, "glGetShaderInfoLog");
    loadGl(api.glCreateProgram, module, "glCreateProgram");
    loadGl(api.glAttachShader, module, "glAttachShader");
    loadGl(api.glLinkProgram, module, "glLinkProgram");
    loadGl(api.glGetProgramiv, module, "glGetProgramiv");
    loadGl(api.glGetProgramInfoLog, module, "glGetProgramInfoLog");
    loadGl(api.glUseProgram, module, "glUseProgram");
    loadGl(api.glDeleteShader, module, "glDeleteShader");
    loadGl(api.glDeleteProgram, module, "glDeleteProgram");
    loadGl(api.glGetUniformLocation, module, "glGetUniformLocation");
    loadGl(api.glUniform1i, module, "glUniform1i");
    loadGl(api.glUniform2f, module, "glUniform2f");
    loadGl(api.glGenFramebuffers, module, "glGenFramebuffers");
    loadGl(api.glBindFramebuffer, module, "glBindFramebuffer");
    loadGl(api.glFramebufferTexture2D, module, "glFramebufferTexture2D");
    loadGl(api.glCheckFramebufferStatus, module, "glCheckFramebufferStatus");
    loadGl(api.glDeleteFramebuffers, module, "glDeleteFramebuffers");
    return api.complete();
}

const char* bootDiagMissingEntry() noexcept { return s_missingEntry; }
const char* bootDiagShaderLog() noexcept { return s_shaderLog; }

void bootDiagSetShaderLog(const char* log) noexcept {
    s_shaderLog[0] = '\0';
    if (log != nullptr) {
        std::strncpy(s_shaderLog, log, kDiagBufferSize - 1);
        s_shaderLog[kDiagBufferSize - 1] = '\0';
    }
}

void bootDiagClear() noexcept {
    s_missingEntry[0] = '\0';
    s_shaderLog[0] = '\0';
}

} // namespace crisp::rhi::gl

#endif // CRISP_RHI_OPENGL
