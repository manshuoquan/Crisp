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
    ct_render_device_factory.cpp
    ct_render_device_ref.cpp
    ct_glyph_atlas.cpp
    ct_rhi_paint_backend.cpp
    null/ct_render_device_null.cpp
)

set_source_files_properties(
    ct_rhi_types.cpp
    ct_render_device_factory.cpp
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
    # The factory needs the macro too, so it can forward kD3D11.
    set_source_files_properties(ct_render_device_factory.cpp
        PROPERTIES COMPILE_DEFINITIONS CRISP_RHI_D3D11)
    # The D3D11 TU is the ONLY place allowed to see platform headers.
    set_source_files_properties(d3d11/ct_render_device_d3d11.cpp
        PROPERTIES COMPILE_DEFINITIONS CRISP_RHI_D3D11)
    # d3dcompiler supplies D3DCompile for the two built-in shaders.
    target_link_libraries(crisp_rhi PRIVATE d3d11 dxgi d3dcompiler)
endif()

add_library(crisp::rhi ALIAS crisp_rhi)
