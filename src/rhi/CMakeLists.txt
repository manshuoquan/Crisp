# ---------------------------------------------------------------------------
# crisp::rhi - RHI rendering layer (docs/ui/11-rhi-architecture.md).
#
# LAYERING: the core sources below are PLATFORM-FREE (no crisp::ui header, no
# <windows.h> / <d3d11.h> / <GL/*>). Only the d3d11/ and gl/ backends may
# include platform headers. CRISP_RHI_NO_PLATFORM is applied to the core
# sources only (never to the whole target).
# ---------------------------------------------------------------------------
add_library(crisp_rhi STATIC
    ct_rhi_types.cpp
    ct_render_device.cpp
    ct_render_device_factory.cpp
    ct_render_device_ref.cpp
    ct_glyph_atlas.cpp
    ct_rhi_paint_backend.cpp
    null/ct_render_device_null.cpp
)

set_source_files_properties(
    ct_rhi_types.cpp
    ct_render_device.cpp
    ct_render_device_ref.cpp
    ct_glyph_atlas.cpp
    ct_rhi_paint_backend.cpp
    null/ct_render_device_null.cpp
    PROPERTIES COMPILE_DEFINITIONS CRISP_RHI_NO_PLATFORM)

target_include_directories(crisp_rhi PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/..>
    $<INSTALL_INTERFACE:include>)

target_compile_features(crisp_rhi PUBLIC cxx_std_17)

# crisp::ui brings crisp::event transitively (CtRhiTrace reuses its
# lock-free ring discipline and the paint backend implements CtPaintBackend).
target_link_libraries(crisp_rhi PUBLIC crisp::ui)

# RHI2: D3D11 backend (off-screen + readback). ON by default on Windows because
# RHI2 is the milestone's deliverable; turn it OFF to build the core layer with
# no GPU API at all (the core sources stay platform-free either way).
option(CRISP_RHI_D3D11 "Build the D3D11 backend (d3d11/dxgi/d3dcompiler)" ON)
if(WIN32 AND CRISP_RHI_D3D11)
    target_sources(crisp_rhi PRIVATE d3d11/ct_render_device_d3d11.cpp)
    # The D3D11 TU is the ONLY place allowed to see platform headers.
    set_source_files_properties(d3d11/ct_render_device_d3d11.cpp
        PROPERTIES COMPILE_DEFINITIONS CRISP_RHI_D3D11)
    # d3dcompiler supplies D3DCompile for the two built-in shaders.
    target_link_libraries(crisp_rhi PRIVATE d3d11 dxgi d3dcompiler)
endif()

# RHI4: OpenGL 3.3 core back-end (off-screen). The factory MUST see BOTH
# backend macros: set_source_files_properties REPLACES COMPILE_DEFINITIONS
# rather than appending, so the definition list is assembled once, after both
# option blocks (doc 12 section 11).
option(CRISP_RHI_OPENGL "Build the OpenGL backend" ON)
set(GL_COMMON_SOURCES
    gl/ct_gl_loader.cpp
    gl/ct_gl_context.cpp
    gl/ct_gl_resources.cpp
    gl/ct_render_device_gl.cpp
    gl/ct_gl_shaders.h)
if(CRISP_RHI_OPENGL)
    if(WIN32)
        set(GL_PLATFORM_SOURCES
            gl/win32/ct_gl_platform_win32.cpp
            gl/win32/ct_gl_context_win32.cpp)
        target_link_libraries(crisp_rhi PRIVATE opengl32 gdi32 user32)
    elseif(UNIX AND NOT APPLE)
        set(GL_PLATFORM_SOURCES gl/egl/ct_gl_platform_egl.cpp)
        target_link_libraries(crisp_rhi PRIVATE EGL ${CMAKE_DL_LIBS})
        # No direct GL symbol is referenced: all 49 entries are resolved at
        # runtime. Keep libGL in DT_NEEDED so dlsym(RTLD_DEFAULT) can see it.
        if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
            target_link_libraries(crisp_rhi PRIVATE
                "-Wl,--no-as-needed" GL "-Wl,--as-needed")
        else()
            target_link_libraries(crisp_rhi PRIVATE GL)
        endif()
    else()
        message(FATAL_ERROR "CRISP_RHI_OPENGL has no platform backend")
    endif()
    target_sources(crisp_rhi PRIVATE ${GL_COMMON_SOURCES} ${GL_PLATFORM_SOURCES})
    set(GL_COMPILE_DEFS CRISP_RHI_OPENGL)
    # W-UI5: an active Wayland platform selects the EGL wayland bridge. The
    # two platform macros are mutually exclusive (docs/ui/17 D1).
    if(UNIX AND NOT APPLE AND CRISP_UI_X11)
        list(APPEND GL_COMPILE_DEFS CRISP_RHI_EGL_X11)
    elseif(UNIX AND NOT APPLE AND CRISP_UI_WAYLAND)
        list(APPEND GL_COMPILE_DEFS CRISP_RHI_EGL_WAYLAND)
    endif()
    set_source_files_properties(${GL_COMMON_SOURCES} ${GL_PLATFORM_SOURCES}
        PROPERTIES COMPILE_DEFINITIONS "${GL_COMPILE_DEFS}")
endif()

# Factory sees the combined list (NO_PLATFORM + D3D11 + OpenGL), assembled
# exactly once after both option blocks (set_source_files_properties REPLACES).
set(CRISP_FACTORY_DEFS CRISP_RHI_NO_PLATFORM)
if(WIN32 AND CRISP_RHI_D3D11)
    list(APPEND CRISP_FACTORY_DEFS CRISP_RHI_D3D11)
endif()
if(CRISP_RHI_OPENGL)
    list(APPEND CRISP_FACTORY_DEFS CRISP_RHI_OPENGL)
endif()
set_source_files_properties(ct_render_device_factory.cpp
    PROPERTIES COMPILE_DEFINITIONS "${CRISP_FACTORY_DEFS}")

# Alias so consumers can link crisp::rhi; EXPORT_NAME matches build-tree alias.
add_library(crisp::rhi ALIAS crisp_rhi)
set_target_properties(crisp_rhi PROPERTIES EXPORT_NAME rhi)
