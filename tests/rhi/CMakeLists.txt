# ---------------------------------------------------------------------------
# rhi_tests - RHI layer unit tests (docs/ui/11-rhi-architecture.md section 8).
#
# NO GPU DEPENDENCY: the suite exercises the headless capture device, the CPU
# reference rasterizer and the device factory. GPU backends get their own
# targets (rhi_d3d11_tests / rhi_gl_tests) registered only when available, so
# this target always builds and runs in CI.
# ---------------------------------------------------------------------------
add_executable(rhi_tests
    main.cpp
    test_rhi_device_null.cpp
    test_rhi_device_ref.cpp
    test_rhi_paint_backend.cpp
    test_rhi_pixel_compare.cpp
    test_rhi_glyph_atlas.cpp
    rhi_alloc_tracking.cpp   # operator new/delete anchor for the
                             # zero-allocation assertions
)

# Reuse the hand-written harness (project rule: no mock framework).
target_include_directories(rhi_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../event)

target_link_libraries(rhi_tests PRIVATE crisp::rhi)
target_compile_features(rhi_tests PRIVATE cxx_std_17)

if(MINGW)
    target_link_options(rhi_tests PRIVATE -mconsole)
endif()


# ---------------------------------------------------------------------------
# rhi_d3d11_tests - the real GPU backend (RHI2). Registered ONLY when the
# backend is built. The tests probe for a device at run time and exit 77
# (Skipped) when none can be created, so a GPU-less CI stays green.
# ---------------------------------------------------------------------------
if(WIN32 AND CRISP_RHI_D3D11)
    add_executable(rhi_d3d11_tests
        main.cpp
        test_rhi_d3d11.cpp
        rhi_alloc_tracking.cpp
    )
    target_include_directories(rhi_d3d11_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../event)
    target_link_libraries(rhi_d3d11_tests PRIVATE crisp::rhi)
    target_compile_definitions(rhi_d3d11_tests PRIVATE CRISP_RHI_D3D11)
    target_compile_features(rhi_d3d11_tests PRIVATE cxx_std_17)
    if(MINGW)
        target_link_options(rhi_d3d11_tests PRIVATE -mconsole)
    endif()
    add_test(NAME rhi_d3d11_tests COMMAND rhi_d3d11_tests)
    set_tests_properties(rhi_d3d11_tests PROPERTIES SKIP_RETURN_CODE 77)
endif()

add_test(NAME rhi_tests COMMAND rhi_tests)
