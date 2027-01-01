cmake_minimum_required(VERSION 3.20)

project(CRISP VERSION 0.1.0 LANGUAGES CXX)

# ---------------------------------------------------------------------------
# Global settings
# ---------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# MinGW 8.1 is a 32-bit compiler; high parallelism may exhaust memory (OOM).
# We cap parallel jobs at 2 for safety (see AGENTS.md -> build & test).
set(CMAKE_BUILD_PARALLEL_LEVEL 2 CACHE STRING "Max parallel build jobs" FORCE)

# GCC/Clang-only warning flags: MSVC rejects -Wall/-Wextra (use /W4 there).
# /utf-8 makes MSVC treat UTF-8 source comments correctly on CP936 hosts.
if(MSVC)
    add_compile_options(/utf-8)
else()
    add_compile_options(-Wall -Wextra)
endif()
# <windows.h> defines min/max macros that break std::min/std::max on MSVC.
if(WIN32)
    add_compile_definitions(NOMINMAX)
endif()

# ---------------------------------------------------------------------------
# Libraries
# ---------------------------------------------------------------------------
add_subdirectory(src/event)
add_subdirectory(src/thread)
add_subdirectory(src/ui)
add_subdirectory(src/rhi)

# Qt bridge (M3/M4): built only when Qt6 is found. The bridge directory runs its
# own find_package(Qt6 COMPONENTS Core Gui QUIET); the top-level guard keeps the
# core library + tests fully Qt-independent (docs/event-system/05-qt-bridge.md
# §5.2 contract #1). Probe Qt6 ONCE here so the guard below can decide.
find_package(Qt6 COMPONENTS Core Gui QUIET)
if(Qt6_FOUND)
    add_subdirectory(src/bridge)
endif()

# ---------------------------------------------------------------------------
# Tests & demos
# ---------------------------------------------------------------------------
enable_testing()

# On headless non-Windows hosts Qt needs the offscreen platform plugin. CTest
# automatically loads CTestCustom.cmake from the build root; Windows keeps its
# native QPA behavior.
if(NOT WIN32)
    configure_file(
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CTestCustom.cmake.in
        ${CMAKE_BINARY_DIR}/CTestCustom.cmake
        @ONLY)
endif()

add_subdirectory(tests/event)
add_subdirectory(tests/thread)
add_subdirectory(tests/ui)
add_subdirectory(tests/rhi)
if(Qt6_FOUND)
    add_subdirectory(tests/bridge)
endif()
add_subdirectory(examples/event_demo)
add_subdirectory(examples/thread_demo)
add_subdirectory(examples/ui_demo)
if(Qt6_FOUND)
    add_subdirectory(examples/qt_bridge_demo)
endif()

# UI6 offline host tool (tools/): pure C++17, zero Qt/Win32. Added after the
# libraries/tests so its golden integration test can link crisp::ui. CMake
# only compiles the checked-in golden header; no build-time code generation.
add_subdirectory(tools/ui6_builder)

# Opt-in local microbenchmarks (never a CI gate; not registered with CTest).
# The vs-Qt event-dispatch comparison needs Qt6 (probed at the top of this
# file). See docs/quality/04 vs-Qt microbenchmark + deterministic gate.
option(CRISP_BUILD_BENCHMARKS
       "Build opt-in local microbenchmarks (not CI-gated)" OFF)
if(CRISP_BUILD_BENCHMARKS)
    add_subdirectory(bench)
endif()

# ---------------------------------------------------------------------------
# Package export (v0.1.0)
#
# All four subsystems are exported as independent CMake packages: a
# component-aware CRISP package (event/thread/ui/rhi) plus standalone
# crisp-{event,thread,ui,rhi} packages. Platform link dependencies for ui/rhi
# are recorded in CRISPBuildOptions.cmake and resolved via find_dependency.
# ---------------------------------------------------------------------------
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(CRISP_INSTALL_CMAKEDIR "${CMAKE_INSTALL_LIBDIR}/cmake/CRISP"
    CACHE STRING "Install directory for the CRISP CMake package")
set(CRISP_INSTALL_EVENT_CMAKEDIR "${CMAKE_INSTALL_LIBDIR}/cmake/crisp-event"
    CACHE STRING "Install directory for the crisp-event CMake package")
set(CRISP_INSTALL_THREAD_CMAKEDIR "${CMAKE_INSTALL_LIBDIR}/cmake/crisp-thread"
    CACHE STRING "Install directory for the crisp-thread CMake package")
set(CRISP_INSTALL_UI_CMAKEDIR "${CMAKE_INSTALL_LIBDIR}/cmake/crisp-ui"
    CACHE STRING "Install directory for the crisp-ui CMake package")
set(CRISP_INSTALL_RHI_CMAKEDIR "${CMAKE_INSTALL_LIBDIR}/cmake/crisp-rhi"
    CACHE STRING "Install directory for the crisp-rhi CMake package")

# The exported names must match the build-tree aliases (crisp::event / thread).
set_target_properties(crisp_event PROPERTIES EXPORT_NAME event)
set_target_properties(crisp_thread PROPERTIES EXPORT_NAME thread)

# Keep the src/<module>/ layout so relative includes inside installed headers
# (e.g. ../../event/ct_receiver.h) resolve unchanged.
install(DIRECTORY src/event/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/event"
        FILES_MATCHING PATTERN "*.h" PATTERN "*.inl")
install(DIRECTORY src/thread/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/thread"
        FILES_MATCHING PATTERN "*.h" PATTERN "*.inl")
install(DIRECTORY src/ui/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/ui"
        FILES_MATCHING PATTERN "*.h" PATTERN "*.inl" PATTERN "*.hpp")
install(DIRECTORY src/rhi/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/rhi"
        FILES_MATCHING PATTERN "*.h" PATTERN "*.inl" PATTERN "*.hpp")
# Shared platform-neutral handle headers (referenced as "platform/...").
install(DIRECTORY src/platform/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/platform"
        FILES_MATCHING PATTERN "*.h")

install(TARGETS crisp_event EXPORT CRISPEventTargets
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        INCLUDES DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
install(TARGETS crisp_thread EXPORT CRISPThreadTargets
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        INCLUDES DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
install(TARGETS crisp_ui EXPORT CRISPUiTargets
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        INCLUDES DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
install(TARGETS crisp_rhi EXPORT CRISPRhiTargets
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        INCLUDES DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")

install(EXPORT CRISPEventTargets
        FILE CRISPEventTargets.cmake
        NAMESPACE crisp::
        DESTINATION "${CRISP_INSTALL_CMAKEDIR}")
install(EXPORT CRISPThreadTargets
        FILE CRISPThreadTargets.cmake
        NAMESPACE crisp::
        DESTINATION "${CRISP_INSTALL_CMAKEDIR}")
install(EXPORT CRISPUiTargets
        FILE CRISPUiTargets.cmake
        NAMESPACE crisp::
        DESTINATION "${CRISP_INSTALL_CMAKEDIR}")
install(EXPORT CRISPRhiTargets
        FILE CRISPRhiTargets.cmake
        NAMESPACE crisp::
        DESTINATION "${CRISP_INSTALL_CMAKEDIR}")

# Record the active platform options so CRISPConfig.cmake can resolve the
# matching find_dependency calls for exported ui/rhi static libraries.
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/CRISPBuildOptions.cmake"
    "set(CRISP_UI_X11 ${CRISP_UI_X11})\n"
    "set(CRISP_UI_WAYLAND ${CRISP_UI_WAYLAND})\n"
    "set(CRISP_UI_QT_HOST_ENABLED ${CRISP_UI_QT_HOST_ENABLED})\n")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/CRISPBuildOptions.cmake"
        DESTINATION "${CRISP_INSTALL_CMAKEDIR}")

configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CRISPConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/CRISPConfig.cmake"
    INSTALL_DESTINATION "${CRISP_INSTALL_CMAKEDIR}")
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/crisp-event-config.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/crisp-event-config.cmake"
    INSTALL_DESTINATION "${CRISP_INSTALL_EVENT_CMAKEDIR}")
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/crisp-thread-config.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/crisp-thread-config.cmake"
    INSTALL_DESTINATION "${CRISP_INSTALL_THREAD_CMAKEDIR}")
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/crisp-ui-config.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/crisp-ui-config.cmake"
    INSTALL_DESTINATION "${CRISP_INSTALL_UI_CMAKEDIR}")
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/crisp-rhi-config.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/crisp-rhi-config.cmake"
    INSTALL_DESTINATION "${CRISP_INSTALL_RHI_CMAKEDIR}")

foreach(_crisp_version_file IN ITEMS
        CRISPConfigVersion.cmake
        crisp-event-config-version.cmake
        crisp-thread-config-version.cmake
        crisp-ui-config-version.cmake
        crisp-rhi-config-version.cmake)
    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/${_crisp_version_file}"
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMinorVersion)
endforeach()

install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/CRISPConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/CRISPConfigVersion.cmake"
        DESTINATION "${CRISP_INSTALL_CMAKEDIR}")
install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/crisp-event-config.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/crisp-event-config-version.cmake"
        DESTINATION "${CRISP_INSTALL_EVENT_CMAKEDIR}")
install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/crisp-thread-config.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/crisp-thread-config-version.cmake"
        DESTINATION "${CRISP_INSTALL_THREAD_CMAKEDIR}")
install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/crisp-ui-config.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/crisp-ui-config-version.cmake"
        DESTINATION "${CRISP_INSTALL_UI_CMAKEDIR}")
install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/crisp-rhi-config.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/crisp-rhi-config-version.cmake"
        DESTINATION "${CRISP_INSTALL_RHI_CMAKEDIR}")
