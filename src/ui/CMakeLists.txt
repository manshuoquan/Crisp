# B-UI: native non-Windows UI platform layer. Default ON on Linux; core-only
# CI jobs must pass -DCRISP_UI_X11=OFF (see docs/ui/16 D8).
option(CRISP_UI_X11 "Build the X11 native UI platform layer" ON)
option(CRISP_UI_WAYLAND "Build the Wayland native UI platform layer" OFF)

# Native platform options are mutually exclusive (docs/ui/17 D1). X11 defaults
# to ON, so enabling Wayland requires an explicit -DCRISP_UI_X11=OFF.
if(UNIX AND NOT APPLE AND CRISP_UI_WAYLAND AND CRISP_UI_X11)
    message(FATAL_ERROR
        "CRISP_UI_WAYLAND and CRISP_UI_X11 are mutually exclusive; "
        "pass -DCRISP_UI_X11=OFF explicitly")
endif()

# ---------------------------------------------------------------------------
# crisp::ui core library (UI1 minimal scaffold)
#
# STATIC library: non-template mechanisms live in .cpp (AGENTS.md §5.3);
# the geometry/trace/state/value types stay in headers. Pure C++17, ZERO Qt
# / Win32 dependency (docs/ui/README.md platform exception clause: the
# platform layer CtPlatformWindow MAY depend on Win32/GDI or Qt — that is
# UI3 and lives separately). Implements docs/ui/04-ui1-architecture.md UI1.
# ---------------------------------------------------------------------------
add_library(crisp_ui STATIC
    ct_geometry.cpp
    ct_widget_trace.cpp
    ct_widget_base.cpp
    ct_paint_types.cpp        # UI2: CtFont operators (others inline)
    ct_painter.cpp            # UI2: state machine + command buffer
    ct_paint_backend_pixel.cpp # UI2: PixelBuffer backend
    ct_backing_store.cpp      # UI2: backing store
    ct_input_mapper.cpp       # UI3: CORE mapper (portable shared
                              #      mapping table ONLY; NO Qt/Win32
                              #      dependency, MUST-7)
    platform/ct_time_anchor.cpp # W-UI1: shared 32-bit platform time anchor
    ct_dispatcher_registry.cpp # UI4: per-thread semantic dispatcher registry
    ct_push_button.cpp        # UI4: explicit button state machine
    ct_line_edit.cpp          # UI4: single-line text editor
    ct_label.cpp              # UI4: plain-text label
    ct_box_layout.cpp         # UI4: two-pass box layout
    ct_focus_chain.cpp        # UI4: explicit focus chain
    ct_style_basic.cpp        # UI5: basic style (compile-time palette)
    ct_check_box.cpp          # UI6/UI7: checkbox (explicit three-state)
    ct_scroll_bar.cpp         # UI6: scroll bar (range/value + drag)
    ct_combo_box.cpp          # UI6: combo box (closed/open + drop-down)
    ct_button_group.cpp       # UI7: exclusive radio group coordinator
    ct_radio_button.cpp       # UI7: radio button
    ct_tool_button.cpp        # UI7: text-only tool button
    ct_frame.cpp              # UI8 W1-b: frame
    ct_group_box.cpp          # UI8 W1-b: group box
    ct_abstract_slider.cpp    # UI8 W1-b: abstract slider base
    ct_slider.cpp             # UI8 W1-b: slider
    ct_progress_bar.cpp       # UI8 W1-b: progress bar
)

# platform layer (WARN-5: REQUIRED on Win32, README exception clause):
if(WIN32)
    target_sources(crisp_ui PRIVATE
        platform/ct_input_mapper_win32.cpp   # Win32 MSG -> CtRawMsg -> mapWin32*
        platform/ct_win32_event_source.cpp
        platform/ct_platform_window_win32.cpp
        platform/ct_paint_backend_gdi.cpp)
elseif(CRISP_UI_X11 AND UNIX AND NOT APPLE)
    find_package(X11 REQUIRED)
    target_sources(crisp_ui PRIVATE
        platform/x11/ct_x11_types.cpp
        platform/x11/ct_x11_mapper.cpp
        platform/x11/ct_x11_event_source.cpp
        platform/x11/ct_platform_window_x11.cpp)
    target_compile_definitions(crisp_ui PUBLIC CRISP_UI_X11)
    target_link_libraries(crisp_ui PUBLIC X11::X11)
elseif(CRISP_UI_WAYLAND AND UNIX AND NOT APPLE)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)
    pkg_check_modules(WAYLAND_EGL REQUIRED IMPORTED_TARGET wayland-egl)
    # ct_wayland_event_source.cpp calls xkb_* (keymap/state/modifiers); the
    # link dependency must be PUBLIC so consumers (ui_tests, dual-run) resolve
    # those symbols when crisp_ui's objects are pulled in.
    pkg_check_modules(XKBCOMMON REQUIRED IMPORTED_TARGET xkbcommon)
    target_sources(crisp_ui PRIVATE
        ../platform/ct_wayland_window_handle.cpp
        platform/wayland/ct_wayland_types.cpp
        platform/wayland/ct_wayland_mapper.cpp
        platform/wayland/ct_wayland_xdg_shell.cpp
        platform/wayland/ct_wayland_event_source.cpp
        platform/wayland/ct_platform_window_wayland.cpp)
    target_compile_definitions(crisp_ui PUBLIC CRISP_UI_WAYLAND)
    target_link_libraries(crisp_ui PUBLIC
        PkgConfig::WAYLAND_CLIENT PkgConfig::WAYLAND_EGL PkgConfig::XKBCOMMON)
endif()

target_include_directories(crisp_ui PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/..>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../event>
    $<INSTALL_INTERFACE:include>)

target_compile_features(crisp_ui PUBLIC cxx_std_17)

# crisp::ui consumes the event subsystem (CtReceiver base, payloads).
target_link_libraries(crisp_ui PUBLIC crisp::event)

# Qt-host mode (C1: Qt-enabled branch; bridge payloads are Qt-dependent,
# MUST-7 keeps them out of the core library; UI3 W-1 adds the host source).
# NOTE: this subdirectory is added BEFORE the top-level find_package(Qt6)
# probe, so it must probe Qt itself (idempotent cache hit).
find_package(Qt6 COMPONENTS Core Gui QUIET)

# W-UI1: make Qt-host intent explicit. Only an ACTIVE UNIX native platform
# suppresses the default (on Windows the Win32 branch coexists with the Qt
# host, and CRISP_UI_X11 is intentionally ignored).
if(UNIX AND NOT APPLE AND (CRISP_UI_WAYLAND OR CRISP_UI_X11))
    set(CRISP_UI_NATIVE_PLATFORM_ACTIVE ON)
else()
    set(CRISP_UI_NATIVE_PLATFORM_ACTIVE OFF)
endif()
if(Qt6_FOUND AND NOT CRISP_UI_NATIVE_PLATFORM_ACTIVE)
    set(CRISP_UI_QT_HOST_DEFAULT ON)
else()
    set(CRISP_UI_QT_HOST_DEFAULT OFF)
endif()
option(CRISP_UI_QT_HOST_ENABLED
       "Build the Qt-host UI branch explicitly" ${CRISP_UI_QT_HOST_DEFAULT})
if(CRISP_UI_QT_HOST_ENABLED AND CRISP_UI_NATIVE_PLATFORM_ACTIVE)
    message(FATAL_ERROR
        "CRISP_UI_QT_HOST_ENABLED=ON is mutually exclusive with "
        "CRISP_UI_WAYLAND=ON or CRISP_UI_X11=ON; pass "
        "-DCRISP_UI_QT_HOST_ENABLED=OFF")
endif()

if(CRISP_UI_QT_HOST_ENABLED)
    target_sources(crisp_ui PRIVATE
        platform/ct_input_mapper_bridge.cpp)      # mapBridge* (Qt-host)
    target_sources(crisp_ui PRIVATE
        platform/ct_qt_host_event_source.cpp)     # CtQtHostEventSource<CtUiEventSet> (W-1)
    target_link_libraries(crisp_ui PRIVATE
        Qt6::Core Qt6::Gui)                       # QEvent/QKeyEvent (QtGui)
endif()

# Alias so consumers can link crisp::ui; EXPORT_NAME matches build-tree alias.
add_library(crisp::ui ALIAS crisp_ui)
set_target_properties(crisp_ui PROPERTIES EXPORT_NAME ui)
