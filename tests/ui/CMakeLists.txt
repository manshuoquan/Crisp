# ---------------------------------------------------------------------------
# Unit tests for crisp::ui (UI1 + UI2; hand-written test doubles, no mock)
# ---------------------------------------------------------------------------
# Qt probe: the ui3_qt_mapper_tests need Core+Gui; the dual-run qt backend
# additionally needs Widgets (QApplication). Probed here (the src/ui probe
# only does Core+Gui).
find_package(Qt6 COMPONENTS Core Gui Widgets QUIET)

# W-UI1/W-UI2: these TUs stay logic-only when the native platform is off, so
# key/keysym normalization, POD validation, xdg table locks and the degraded
# window contract are covered on Windows/headless CI too. With Wayland on,
# crisp_ui already owns every TU and linking it twice would be an error.
if(CRISP_UI_WAYLAND AND UNIX AND NOT APPLE)
    set(CRISP_UI_WAYLAND_ACTIVE ON)
else()
    set(CRISP_UI_WAYLAND_ACTIVE OFF)
endif()

set(UI_TEST_EXTRA_SOURCES)
if(NOT CRISP_UI_WAYLAND_ACTIVE)
    list(APPEND UI_TEST_EXTRA_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/../../src/platform/ct_wayland_window_handle.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../src/ui/platform/wayland/ct_wayland_types.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../src/ui/platform/wayland/ct_wayland_mapper.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../src/ui/platform/wayland/ct_wayland_xdg_shell.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../src/ui/platform/wayland/ct_wayland_event_source.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../src/ui/platform/wayland/ct_platform_window_wayland.cpp)
endif()

add_executable(ui_tests
    main.cpp
    alloc_tracking.cpp
    test_ct_geometry.cpp
    test_ct_widget_trace.cpp
    test_ct_widget_base.cpp
    test_ct_paint_types.cpp
    test_ct_painter.cpp
    test_ct_paint_raster.cpp    # UI8 W1-a: integer raster + geometry commands
    test_ct_paint_backend_pixel.cpp
    test_ct_backing_store.cpp
    test_ct_input_mapper.cpp     # UI3: mapper table-driven tests
    test_ct_time_anchor.cpp      # W-UI1: shared 32-bit time anchor tests
    test_ct_wayland_mapper.cpp   # W-UI1: portable keysym/key/mouse mapper
    platform/test_wayland_platform.cpp # W-UI2: POD/xdg/window logic
    ${UI_TEST_EXTRA_SOURCES}
    test_ct_push_button.cpp      # UI4: button state machine + click
    test_ct_line_edit.cpp        # UI4: text editing + semantic events
    test_ct_label.cpp            # UI4: label text + size hint
    test_ct_box_layout.cpp       # UI4: two-pass layout golden cases
    test_ct_focus_chain.cpp      # UI4: focus stepping + trace pairing
    test_ct_style_basic.cpp      # UI5: style palette + paint delegation
    test_ct_check_box.cpp        # UI6: checkbox toggle + payload + paint
    test_ct_scroll_bar.cpp       # UI6: scroll value/drag/step + paint
    test_ct_combo_box.cpp        # UI6: combo open/close + selection + paint
    test_ct_ui7_widgets.cpp      # UI7: tri-state, checkable and radio group
    test_ct_ui8_w1b.cpp          # UI8 W1-b: frame/groupbox/slider/progressbar
)

# Reuse the event test harness header (project rule: hand-written, no mock).
target_include_directories(ui_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../event)

target_link_libraries(ui_tests PRIVATE crisp::ui crisp::event)

# MinGW: crisp_ui's Win32 platform layer (GDI/user32) pulls the GUI
# subsystem; force the console subsystem so the test main() links.
if(MINGW)
    # MinGW 8.1 is a 32-bit compiler; the combined UI test TU set can
    # exhaust its heap under -O3.
    target_compile_options(ui_tests PRIVATE -O0)
    target_link_options(ui_tests PRIVATE -mconsole)
endif()

add_test(NAME ui_tests COMMAND ui_tests)

# UI3 platform smoke (platform-required, enabled under if(WIN32), P9/W-3):
if(WIN32)
    add_executable(ui3_platform_tests
        platform/main.cpp
        platform/test_win32_smoke.cpp)
    target_include_directories(ui3_platform_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../event)
    target_link_libraries(ui3_platform_tests PRIVATE crisp::ui crisp::event)
    # MinGW: the GDI/user32 imports in crisp_ui (platform layer) pull the
    # GUI subsystem; force the console subsystem so the test main() links
    # (same flag as ui_tests, which links successfully).
    if(MINGW)
        target_link_options(ui3_platform_tests PRIVATE -mconsole)
    endif()
    add_test(NAME ui3_platform_tests COMMAND ui3_platform_tests)
endif()

# UI3 Qt-host mapper tests (C1: mapBridge* is Qt-dependent - run under a
# Qt-enabled test target; bridge payloads include QString/Qt::Key):
if(Qt6_FOUND AND CRISP_UI_QT_HOST_ENABLED)
    add_executable(ui3_qt_mapper_tests
        platform/main_qt.cpp
        platform/test_ct_input_mapper_qt.cpp)
    target_include_directories(ui3_qt_mapper_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../event)
    target_link_libraries(ui3_qt_mapper_tests PRIVATE
        crisp::ui crisp::event Qt6::Core Qt6::Gui)
    if(MINGW)
        target_link_options(ui3_qt_mapper_tests PRIVATE -mconsole)
    endif()
    add_test(NAME ui3_qt_mapper_tests COMMAND ui3_qt_mapper_tests)
endif()

# B-UI2: native X11 platform tests (Qt-free; window case needs Xvfb in CI).
if(CRISP_UI_X11 AND UNIX AND NOT APPLE)
    add_executable(ui3_x11_platform_tests
        platform/main.cpp
        platform/test_x11_platform.cpp
        platform/alloc_counter.cpp)
    target_include_directories(ui3_x11_platform_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../event
        ${CMAKE_CURRENT_SOURCE_DIR}/platform)
    target_link_libraries(ui3_x11_platform_tests PRIVATE crisp::ui crisp::event)
    add_test(NAME ui3_x11_platform_tests COMMAND ui3_x11_platform_tests)

    add_executable(dual_run_ui_x11
        dual/dual_main_x11.cpp
        dual/ui_dual_driver.cpp)
    target_include_directories(dual_run_ui_x11 PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../event
        ${CMAKE_CURRENT_SOURCE_DIR}/dual)
    target_link_libraries(dual_run_ui_x11 PRIVATE crisp::ui crisp::event)
    add_test(NAME dual_run_ui_x11 COMMAND dual_run_ui_x11 --log=ui_x11.log)

    # Always registered: the comparator falls back to a golden trace when
    # Qt6 is not configured, so the native path is never silently unchecked.
    add_test(NAME dual_ui_x11_compare
        COMMAND ${CMAKE_COMMAND}
            -DCRISP_UI_QT_ENABLED=${CRISP_UI_QT_HOST_ENABLED}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/compare_ui_x11.cmake)
    set(dual_ui_x11_deps dual_run_ui_x11)
    if(Qt6_FOUND AND CRISP_UI_QT_HOST_ENABLED)
        list(APPEND dual_ui_x11_deps dual_run_ui_qt)
    endif()
    set_tests_properties(dual_ui_x11_compare PROPERTIES
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        DEPENDS "${dual_ui_x11_deps}")
endif()

# W-UI2/W-UI3: native Wayland platform tests. Pure logic, no compositor
# needed. Registered on EVERY platform so the zero-allocation gate always
# runs; when the native platform is off, the portable TUs are compiled into
# this binary, otherwise they come from crisp::ui. alloc_counter.cpp defines
# global operator new hooks and is linked ONLY here (no other ui test binary
# sees them).
set(WAYLAND_TEST_EXTRA_SOURCES)
if(NOT CRISP_UI_WAYLAND_ACTIVE)
    list(APPEND WAYLAND_TEST_EXTRA_SOURCES ${UI_TEST_EXTRA_SOURCES})
endif()
add_executable(ui3_wayland_platform_tests
    platform/main.cpp
    platform/test_wayland_platform.cpp
    platform/test_wayland_event_source.cpp
    platform/alloc_counter.cpp
    ${WAYLAND_TEST_EXTRA_SOURCES})
target_include_directories(ui3_wayland_platform_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../event
    ${CMAKE_CURRENT_SOURCE_DIR}/platform)
target_link_libraries(ui3_wayland_platform_tests PRIVATE crisp::ui crisp::event)
if(MINGW)
    # crisp_ui's Win32 platform layer pulls the GUI subsystem; force a console
    # subsystem so the test main() links (same as ui_tests).
    target_compile_options(ui3_wayland_platform_tests PRIVATE -O0)
    target_link_options(ui3_wayland_platform_tests PRIVATE -mconsole)
endif()
add_test(NAME ui3_wayland_platform_tests COMMAND ui3_wayland_platform_tests)

# W-UI4: native Wayland widget-tree dual-run (docs/ui/17 D11/D12). Same
# CtUiDualModel + fixed semantic sequence as the X11/Qt backends, mapped
# through the portable Wayland mapper (synthetic messages - no compositor).
# Registered on EVERY platform: with the native platform off the portable
# mapper TUs are compiled into this binary (like ui3_wayland_platform_tests),
# otherwise they come from crisp::ui.
set(WAYLAND_DUAL_EXTRA_SOURCES)
if(NOT CRISP_UI_WAYLAND_ACTIVE)
    list(APPEND WAYLAND_DUAL_EXTRA_SOURCES ${UI_TEST_EXTRA_SOURCES})
endif()
add_executable(dual_run_ui_wayland
    dual/dual_main_wayland.cpp
    dual/ui_dual_driver.cpp
    ${WAYLAND_DUAL_EXTRA_SOURCES})
target_include_directories(dual_run_ui_wayland PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../event
    ${CMAKE_CURRENT_SOURCE_DIR}/dual)
target_link_libraries(dual_run_ui_wayland PRIVATE crisp::ui crisp::event)
if(MINGW)
    target_compile_options(dual_run_ui_wayland PRIVATE -O0)
    target_link_options(dual_run_ui_wayland PRIVATE -mconsole)
endif()
add_test(NAME dual_run_ui_wayland COMMAND dual_run_ui_wayland --log=ui_wayland.log)

# Always registered: the comparator falls back to the 19-line golden trace
# when Qt6 is not configured, so the native path is never silently unchecked.
add_test(NAME dual_ui_wayland_compare
    COMMAND ${CMAKE_COMMAND}
        -DCRISP_UI_QT_ENABLED=${CRISP_UI_QT_HOST_ENABLED}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/compare_ui_wayland.cmake)
set(dual_ui_wayland_deps dual_run_ui_wayland)
if(Qt6_FOUND AND CRISP_UI_QT_HOST_ENABLED)
    list(APPEND dual_ui_wayland_deps dual_run_ui_qt)
endif()
set_tests_properties(dual_ui_wayland_compare PROPERTIES
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    DEPENDS "${dual_ui_wayland_deps}")

# ---------------------------------------------------------------------------
# Widget-tree dual-run verification (UI3 O4: 控件树级完整双跑, §17). Two
# executables drive the SAME widget tree + SAME semantic input sequence
# through DIFFERENT mapper modes (Win32 raw messages vs Qt-host bridge
# payloads), write their semantic-event logs, and ctest compares them
# byte-for-byte (MUST-3/D12/WARN-2: text/timestamp excluded by the model
# log format). Mirrors tests/bridge dual-run (M3 §6.2).
# ---------------------------------------------------------------------------
if(WIN32)
    add_executable(dual_run_ui_win32
        dual/dual_main_win32.cpp
        dual/ui_dual_driver.cpp)
    target_include_directories(dual_run_ui_win32 PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../event
        ${CMAKE_CURRENT_SOURCE_DIR}/dual)
    target_link_libraries(dual_run_ui_win32 PRIVATE crisp::ui crisp::event)
    if(MINGW)
        # MinGW 8.1 is a 32-bit compiler; the O4 driver TU includes the
        # full widget stack and can exhaust its heap under -O3.
        target_compile_options(dual_run_ui_win32 PRIVATE -O0)
        target_link_options(dual_run_ui_win32 PRIVATE -mconsole)
    endif()
    add_test(NAME dual_run_ui_win32
        COMMAND dual_run_ui_win32 --log=ui_win32.log)
endif()

if(Qt6_FOUND AND CRISP_UI_QT_HOST_ENABLED)
    add_executable(dual_run_ui_qt
        dual/dual_main_qt.cpp
        dual/ui_dual_driver.cpp)
    target_include_directories(dual_run_ui_qt PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../event
        ${CMAKE_CURRENT_SOURCE_DIR}/dual)
    target_link_libraries(dual_run_ui_qt PRIVATE
        crisp::ui crisp::event Qt6::Core Qt6::Gui Qt6::Widgets)
    if(MINGW)
        target_compile_options(dual_run_ui_qt PRIVATE -O0)
        target_link_options(dual_run_ui_qt PRIVATE -mconsole)
    endif()
    add_test(NAME dual_run_ui_qt
        COMMAND dual_run_ui_qt --log=ui_qt.log)
endif()

# Comparator (only when BOTH backends exist — needs WIN32 + Qt6).
if(WIN32 AND Qt6_FOUND AND CRISP_UI_QT_HOST_ENABLED)
    add_test(NAME dual_ui_compare
        COMMAND ${CMAKE_COMMAND}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/compare_ui_dual.cmake)
    set_tests_properties(dual_ui_compare PROPERTIES
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        DEPENDS "dual_run_ui_win32;dual_run_ui_qt")
endif()
