// main.cpp - rhi_tests entry point (crisp::rhi).
//
// Runs every registered TEST_CASE in the rhi test executable. No GPU needed:
// the suite covers the Null capture device, the CPU reference rasterizer and
// the device factory (docs/ui/11-rhi-architecture.md section 8).

#include <cstdio>

#include "test_harness.h"

int main() {
    const int failures = ::test::CtTestRegistry::instance().runAll();
    if (failures == 0) {
        std::printf("ALL RHI TESTS PASSED\n");
        return 0;
    }
    std::printf("%d RHI TEST(S) FAILED\n", failures);
    return 1;
}
