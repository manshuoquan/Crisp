# compare_ui_x11.cmake - X11 vs Qt widget-tree dual-run comparator (B-UI2).
#
# Compares ui_x11.log against ui_qt.log byte-for-byte when a Qt backend is
# available. When Qt6 is absent from the configure, compares against the
# fixed golden trace instead, so the native X11 path is still gated.
# Runs via `cmake -P` with WORKING_DIRECTORY set to tests/ui build dir;
# DEPENDS guarantees the X11 backend ran first.

set(x11_log "${CMAKE_CURRENT_BINARY_DIR}/ui_x11.log")
set(qt_log "${CMAKE_CURRENT_BINARY_DIR}/ui_qt.log")

if(NOT EXISTS "${x11_log}")
    message(FATAL_ERROR "ui_x11.log not found at ${x11_log}")
endif()

file(READ "${x11_log}" x11_contents)
string(LENGTH "${x11_contents}" x11_len)
if(x11_len EQUAL 0)
    message(FATAL_ERROR "ui_x11.log is EMPTY (backend failed to write?)")
endif()

# Golden trace from docs/ui/09 §4 (Win32/Qt widget-tree dual-run baseline).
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

if(NOT x11_contents STREQUAL golden_trace)
    message(FATAL_ERROR
        "X11 log does not match golden trace:\n--- actual ---\n${x11_contents}\n--- expected ---\n${golden_trace}")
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
    if(NOT x11_contents STREQUAL qt_contents)
        message(FATAL_ERROR
            "X11/Qt UI dual-run mismatch:\n--- ui_x11.log ---\n${x11_contents}\n--- ui_qt.log ---\n${qt_contents}")
    endif()
    message(STATUS "X11/Qt UI dual-run: both logs byte-identical to golden")
else()
    # Configure-time Qt6 absence: ignore any stale ui_qt.log from an earlier
    # build-tree configuration; the native path is still golden-gated.
    message(STATUS "X11 UI dual-run: golden trace verified (Qt backend not configured)")
endif()
