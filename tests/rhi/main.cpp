// main.cpp - rhi_tests entry point (crisp::rhi).
//
// Runs every registered TEST_CASE in the rhi test executable. No GPU needed:
// the suite covers the Null capture device, the CPU reference rasterizer and
// the device factory (docs/ui/11-rhi-architecture.md section 8).

#include <cstdio>

#include "test_harness.h"
#ifdef CRISP_RHI_D3D11
#include "rhi/d3d11/ct_render_device_d3d11.h"
#endif

int main() {
    // Unbuffered output: ctest redirects stdout/stderr to files, and a
    // crash would otherwise swallow the buffered log (block buffering on
    // redirected streams loses everything up to the crash point).
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::setvbuf(stderr, nullptr, _IONBF, 0);
#ifdef CRISP_RHI_D3D11
    // A GPU-less environment (CI, remote session) exits with 77 so ctest
    // reports SKIPPED instead of FAILED.
    {
        crisp::rhi::CtRhiError probeErr = crisp::rhi::CtRhiError::kOk;
        crisp::rhi::CtRhiDeviceDesc probeDesc;
        probeDesc.api = crisp::rhi::CtRhiApi::kD3D11;
        probeDesc.surfaceSize = crisp::rhi::CtRhiSize{8, 8};
        if (!crisp::rhi::CtRenderDeviceD3D11::create(probeDesc, probeErr)) {
            std::printf("SKIP: no D3D11 device available\n");
            return 77;
        }
    }
#endif
    const int failures = ::test::CtTestRegistry::instance().runAll();
    if (failures == 0) {
        std::printf("ALL RHI TESTS PASSED\n");
        return 0;
    }
    std::printf("%d RHI TEST(S) FAILED\n", failures);
    return 1;
}
