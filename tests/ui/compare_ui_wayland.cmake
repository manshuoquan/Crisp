# compare_ui_wayland.cmake - Wayland vs Qt widget-tree dual-run comparator
# (W-UI4, docs/ui/17 D11/D12). Compares ui_wayland.log against ui_qt.log
# byte-for-byte when a Qt host backend is available. When Qt6 is absent from
# the configure, compares against the fixed 19-line golden trace from
# docs/ui/09 section 4 instead, so the native Wayland path is still gated.
# Runs via `cmake -P` with WORKING_DIRECTORY set to the tests/ui build dir;
# DEPENDS guarantees the Wayland backend ran first.

# In script mode `CMAKE_CURRENT_BINARY_DIR` is the process working directory,
# which ctest sets to the tests/ui build dir. Same as compare_ui_x11.cmake.
set(wayland_log "${CMAKE_CURRENT_BINARY_DIR}/ui_wayland.log")
set(qt_log "${CMAKE_CURRENT_BINARY_DIR}/ui_qt.log")

if(NOT EXISTS "${wayland_log}")
    message(FATAL_ERROR "ui_wayland.log not found at ${wayland_log}")
endif()

file(READ "${wayland_log}" wayland_contents)
string(LENGTH "${wayland_contents}" wayland_len)
if(wayland_len EQUAL 0)
    message(FATAL_ERROR "ui_wayland.log is EMPTY (backend failed to write?)")
endif()

# Authoritative 19-line golden from docs/ui/09 section 4 (identical to
# compare_ui_x11.cmake / compare_ui_dual.cmake). This is the ONLY golden
# source: the native log must match it before any Qt cross-check, so two
# identically wrong logs cannot pass.
set(golden_trace [=[F 4
C 40 15
F 4
F 3
F 3
F 4
C 10 12
T 7 2
C 10 12
T 8 2
T 9 1
T 9 2
T 5 2
T 6 2
T 5 0
V 12 50
V 12 3
V 13 75
T 11 2
]=])

if(NOT wayland_contents STREQUAL golden_trace)
    message(FATAL_ERROR
        "Wayland log does not match golden trace:\n--- actual ---\n${wayland_contents}\n--- expected ---\n${golden_trace}")
endif()

if(CRISP_UI_QT_ENABLED)
    if(NOT EXISTS "${qt_log}")
        message(FATAL_ERROR
            "Qt backend was configured but ui_qt.log not found at ${qt_log}")
    endif()
    file(READ "${qt_log}" qt_contents)
    string(LENGTH "${qt_contents}" qt_len)
    if(qt_len EQUAL 0)
        message(FATAL_ERROR "ui_qt.log is EMPTY (backend failed to write?)")
    endif()
    if(NOT qt_contents STREQUAL golden_trace)
        message(FATAL_ERROR
            "Qt log does not match golden trace:\n--- actual ---\n${qt_contents}\n--- expected ---\n${golden_trace}")
    endif()
    if(NOT wayland_contents STREQUAL qt_contents)
        message(FATAL_ERROR
            "Wayland/Qt UI dual-run mismatch:\n--- ui_wayland.log ---\n${wayland_contents}\n--- ui_qt.log ---\n${qt_contents}")
    endif()
    message(STATUS "Wayland/Qt UI dual-run: both logs byte-identical to golden")
else()
    # Configure-time Qt6 absence: ignore any stale ui_qt.log from an earlier
    # build-tree configuration; the native path is still golden-gated.
    message(STATUS "Wayland UI dual-run: golden trace verified (Qt backend not configured)")
endif()
