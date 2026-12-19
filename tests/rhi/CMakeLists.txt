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


# ---------------------------------------------------------------------------
# rhi_gl_tests - the OpenGL 3.3 core back-end (RHI4). Registered only when the
# backend is built. CRISP_RHI_OPENGL is defined ONLY on this target: putting it
# on rhi_tests would make main.cpp's `return 77` skip all 59 GPU-free cases
# (doc 12 section 1.1 R4-G2 / section 10.1).
# ---------------------------------------------------------------------------
if(CRISP_RHI_OPENGL)
    add_executable(rhi_gl_tests
        gl_main.cpp
        test_rhi_gl.cpp
        rhi_alloc_tracking.cpp
    )
    target_include_directories(rhi_gl_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../event)
    target_link_libraries(rhi_gl_tests PRIVATE crisp::rhi)
    target_compile_definitions(rhi_gl_tests PRIVATE CRISP_RHI_OPENGL)
    target_compile_features(rhi_gl_tests PRIVATE cxx_std_17)
    if(MINGW)
        target_link_options(rhi_gl_tests PRIVATE -mconsole)
    endif()
    add_test(NAME rhi_gl_tests COMMAND rhi_gl_tests)
    set_tests_properties(rhi_gl_tests PROPERTIES SKIP_RETURN_CODE 77)
endif()

# ---------------------------------------------------------------------------
# rhi_gl_present_tests - RHI5 window-present suite (doc 13). SEPARATE target
# with its own probe entry; CRISP_RHI_OPENGL defined ONLY here (never on
# rhi_tests). SKIP_RETURN_CODE 77: headless desktops skip window cases, but
# failures still take priority (gl_present_main.cpp).
# ---------------------------------------------------------------------------
if(CRISP_RHI_OPENGL AND (WIN32 OR (UNIX AND NOT APPLE AND CRISP_UI_X11)))
    add_executable(rhi_gl_present_tests
        gl_present_main.cpp
        test_rhi_gl_present.cpp
    )
    target_include_directories(rhi_gl_present_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../event)
    target_link_libraries(rhi_gl_present_tests PRIVATE
        crisp::rhi crisp::ui crisp::event)
    target_compile_definitions(rhi_gl_present_tests PRIVATE CRISP_RHI_OPENGL)
    target_compile_features(rhi_gl_present_tests PRIVATE cxx_std_17)
    # test_rhi_gl_present.cpp uses std::unique_ptr (via FrameKit).
    if(MINGW)
        target_link_options(rhi_gl_present_tests PRIVATE -mconsole)
    endif()
    add_test(NAME rhi_gl_present_tests COMMAND rhi_gl_present_tests)
    set_tests_properties(rhi_gl_present_tests PROPERTIES SKIP_RETURN_CODE 77)
    if(UNIX AND NOT APPLE AND CRISP_UI_X11)
        set_tests_properties(rhi_gl_present_tests PROPERTIES ENVIRONMENT
            "EGL_PLATFORM=x11;LIBGL_ALWAYS_SOFTWARE=1")
    endif()
endif()

# ---------------------------------------------------------------------------
# W-UI5: rhi_gl_wayland_present_tests - RHI5/RHI6/RHI7 window present on the
# Wayland platform. Reuses the SAME probe entry and adapter TU as the X11
# present target; CRISP_UI_WAYLAND comes PUBLIC from crisp::ui. EGL_PLATFORM is
# isolated to "wayland" on this target only, so linux-gl (surfaceless) and
# linux-gl-present (x11) keep their existing environment (docs/ui/17 D10/D12).
# ---------------------------------------------------------------------------
if(CRISP_RHI_OPENGL AND UNIX AND NOT APPLE AND CRISP_UI_WAYLAND)
    add_executable(rhi_gl_wayland_present_tests
        gl_present_main.cpp
        test_rhi_gl_present.cpp
    )
    target_include_directories(rhi_gl_wayland_present_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../event)
    target_link_libraries(rhi_gl_wayland_present_tests PRIVATE
        crisp::rhi crisp::ui crisp::event)
    target_compile_definitions(rhi_gl_wayland_present_tests PRIVATE CRISP_RHI_OPENGL)
    target_compile_features(rhi_gl_wayland_present_tests PRIVATE cxx_std_17)
    add_test(NAME rhi_gl_wayland_present_tests COMMAND rhi_gl_wayland_present_tests)
    set_tests_properties(rhi_gl_wayland_present_tests PROPERTIES
        SKIP_RETURN_CODE 77
        ENVIRONMENT "EGL_PLATFORM=wayland;LIBGL_ALWAYS_SOFTWARE=1")
endif()
