// gl_main.cpp - rhi_gl_tests entry point (crisp::rhi, RHI4).
//
// Separate entry point so CRISP_RHI_OPENGL is defined ONLY on this target:
// rhi_tests keeps all 59 GPU-free cases running everywhere (doc 12 R4-G2).
// Probe for a >=3.3 core device at startup; without one, return 77 so ctest
// reports SKIPPED instead of FAILED (CI has only GL 1.1 / GDI Generic).

#include <cstdio>

#include "test_harness.h"
#ifdef CRISP_RHI_OPENGL
#include "rhi/gl/ct_gl_loader.h"
#include "rhi/gl/ct_render_device_gl.h"
#endif

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::setvbuf(stderr, nullptr, _IONBF, 0);
#ifdef CRISP_RHI_OPENGL
    {
        // The probe device MUST be destroyed in this scope: invariant I1
        // allows only one live GL device per thread, so leaving it alive
        // would make every test create() fail with kResourceLimit.
        crisp::rhi::CtRhiError probeErr = crisp::rhi::CtRhiError::kOk;
        crisp::rhi::CtRhiDeviceDesc probeDesc;
        probeDesc.api = crisp::rhi::CtRhiApi::kOpenGL;
        probeDesc.surfaceSize = crisp::rhi::CtRhiSize{8, 8};
        auto probe = crisp::rhi::CtRenderDeviceGl::create(probeDesc, probeErr);
        if (!probe) {
            // Doc 12 section 10.1: surface the missing entry / shader log so
            // a GL-less CI skip is actionable, not a silent "no device".
            std::printf("SKIP: no OpenGL >= 3.3 core device available (%s)\n",
                        crisp::rhi::toString(probeErr));
            const char* missing = crisp::rhi::gl::bootDiagMissingEntry();
            const char* shaderLog = crisp::rhi::gl::bootDiagShaderLog();
            if (missing != nullptr && missing[0] != '\0')
                std::printf("  missing entry: %s\n", missing);
            if (shaderLog != nullptr && shaderLog[0] != '\0')
                std::printf("  shader log: %s\n", shaderLog);
            return 77;
        }
    }
#endif
    const int failures = ::test::CtTestRegistry::instance().runAll();
    if (failures == 0) {
        std::printf("ALL RHI GL TESTS PASSED\n");
        return 0;
    }
    std::printf("%d RHI GL TEST(S) FAILED\n", failures);
    return 1;
}
