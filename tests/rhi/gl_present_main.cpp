// gl_present_main.cpp - rhi_gl_present_tests entry (RHI5, doc 13 section 7).
//
// Probe first (no GL >=3.3 -> return 77). Then runAll(); FAILURES TAKE
// PRIORITY over skip (review BLOCK-2): a real red test must never be masked
// as SKIP. Only when failures == 0 and an environment-only skip was recorded
// do we return 77.

#include <cstdio>

#include "rhi/gl/ct_render_device_gl.h"
#include "rhi_present_skip.h"
#include "test_harness.h"

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::setvbuf(stderr, nullptr, _IONBF, 0);
#ifdef CRISP_RHI_OPENGL
    {
        // I1: the probe device MUST be destroyed in this scope, otherwise
        // every test's create() would fail with kResourceLimit.
        crisp::rhi::CtRhiError err = crisp::rhi::CtRhiError::kOk;
        crisp::rhi::CtRhiDeviceDesc desc;
        desc.api = crisp::rhi::CtRhiApi::kOpenGL;
        desc.surfaceSize = crisp::rhi::CtRhiSize{8, 8};
        auto probe = crisp::rhi::CtRenderDeviceGl::create(desc, err);
        if (!probe) {
            std::printf("SKIP: no OpenGL >= 3.3 device (%s)\n",
                        crisp::rhi::toString(err));
            return 77;
        }
    }
#endif
    const int failures = ::test::CtTestRegistry::instance().runAll();
    if (failures > 0) {
        std::printf("%d RHI PRESENT TEST(S) FAILED\n", failures);
        return 1; // FAILURES FIRST - never mask a red test as SKIP
    }
    if (crisp::test::headlessSkipped()) {
        std::printf("SKIP: window-present cases skipped (headless desktop)\n");
        return 77;
    }
    std::printf("ALL RHI PRESENT TESTS PASSED\n");
    return 0;
}
