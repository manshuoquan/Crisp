// ct_gl_loader.cpp - entry-point resolution + bootstrap diagnostics (RHI4).

#include "ct_gl_loader.h"

#ifdef CRISP_RHI_OPENGL

#include <cstdio>
#include <cstring>

#include "ct_gl_api.h"
#include "ct_gl_platform.h"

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

template <typename Pfn>
void loadGl(Pfn& slot, CtGlPlatform& platform, const char* name) noexcept {
    // void* -> typed PFN: platform resolvers return void* by contract; the
    // exact signature is declared in ct_gl_api.h.
    void* entry = platform.resolveEntry(name);
    if (entry == nullptr)
        recordMissing(name);
    slot = reinterpret_cast<Pfn>(entry);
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

bool glResolve(CtGlApi& api, CtGlPlatform& platform) noexcept {
    // 49 GL entries, section 4.2 order. Every slot is validated non-null by
    // platform.resolveEntry()/complete(); no lazy resolution in the hot path.
    loadGl(api.glGetString, platform, "glGetString");
    loadGl(api.glGetIntegerv, platform, "glGetIntegerv");
    loadGl(api.glGetError, platform, "glGetError");
    loadGl(api.glEnable, platform, "glEnable");
    loadGl(api.glDisable, platform, "glDisable");
    loadGl(api.glViewport, platform, "glViewport");
    loadGl(api.glScissor, platform, "glScissor");
    loadGl(api.glDrawArrays, platform, "glDrawArrays");
    loadGl(api.glReadPixels, platform, "glReadPixels");
    loadGl(api.glPixelStorei, platform, "glPixelStorei");
    loadGl(api.glBlendFunc, platform, "glBlendFunc");
    loadGl(api.glGenTextures, platform, "glGenTextures");
    loadGl(api.glBindTexture, platform, "glBindTexture");
    loadGl(api.glDeleteTextures, platform, "glDeleteTextures");
    loadGl(api.glTexImage2D, platform, "glTexImage2D");
    loadGl(api.glTexSubImage2D, platform, "glTexSubImage2D");
    loadGl(api.glTexParameteri, platform, "glTexParameteri");
    loadGl(api.glActiveTexture, platform, "glActiveTexture");
    loadGl(api.glGenBuffers, platform, "glGenBuffers");
    loadGl(api.glBindBuffer, platform, "glBindBuffer");
    loadGl(api.glBufferData, platform, "glBufferData");
    loadGl(api.glBufferSubData, platform, "glBufferSubData");
    loadGl(api.glDeleteBuffers, platform, "glDeleteBuffers");
    loadGl(api.glGenVertexArrays, platform, "glGenVertexArrays");
    loadGl(api.glBindVertexArray, platform, "glBindVertexArray");
    loadGl(api.glDeleteVertexArrays, platform, "glDeleteVertexArrays");
    loadGl(api.glEnableVertexAttribArray, platform,
           "glEnableVertexAttribArray");
    loadGl(api.glVertexAttribPointer, platform, "glVertexAttribPointer");
    loadGl(api.glCreateShader, platform, "glCreateShader");
    loadGl(api.glShaderSource, platform, "glShaderSource");
    loadGl(api.glCompileShader, platform, "glCompileShader");
    loadGl(api.glGetShaderiv, platform, "glGetShaderiv");
    loadGl(api.glGetShaderInfoLog, platform, "glGetShaderInfoLog");
    loadGl(api.glCreateProgram, platform, "glCreateProgram");
    loadGl(api.glAttachShader, platform, "glAttachShader");
    loadGl(api.glLinkProgram, platform, "glLinkProgram");
    loadGl(api.glGetProgramiv, platform, "glGetProgramiv");
    loadGl(api.glGetProgramInfoLog, platform, "glGetProgramInfoLog");
    loadGl(api.glUseProgram, platform, "glUseProgram");
    loadGl(api.glDeleteShader, platform, "glDeleteShader");
    loadGl(api.glDeleteProgram, platform, "glDeleteProgram");
    loadGl(api.glGetUniformLocation, platform, "glGetUniformLocation");
    loadGl(api.glUniform1i, platform, "glUniform1i");
    loadGl(api.glUniform2f, platform, "glUniform2f");
    loadGl(api.glGenFramebuffers, platform, "glGenFramebuffers");
    loadGl(api.glBindFramebuffer, platform, "glBindFramebuffer");
    loadGl(api.glFramebufferTexture2D, platform, "glFramebufferTexture2D");
    loadGl(api.glCheckFramebufferStatus, platform,
           "glCheckFramebufferStatus");
    loadGl(api.glDeleteFramebuffers, platform, "glDeleteFramebuffers");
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

void bootDiagRecordMissing(const char* name) noexcept { recordMissing(name); }

} // namespace crisp::rhi::gl

#endif // CRISP_RHI_OPENGL
