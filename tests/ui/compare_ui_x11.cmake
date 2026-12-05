# compare_ui_x11.cmake - X11 vs Qt widget-tree dual-run comparator (B-UI2).
#
# Compares ui_x11.log against ui_qt.log byte-for-byte and rejects empty logs.
# Runs via `cmake -P` with WORKING_DIRECTORY set to tests/ui build dir;
# DEPENDS guarantees both backends ran first.

set(x11_log "${CMAKE_CURRENT_BINARY_DIR}/ui_x11.log")
set(qt_log "${CMAKE_CURRENT_BINARY_DIR}/ui_qt.log")

if(NOT EXISTS "${x11_log}")
    message(FATAL_ERROR "ui_x11.log not found at ${x11_log}")
endif()
if(NOT EXISTS "${qt_log}")
    message(FATAL_ERROR "ui_qt.log not found at ${qt_log}")
endif()

file(READ "${x11_log}" x11_contents)
file(READ "${qt_log}" qt_contents)
string(LENGTH "${x11_contents}" x11_len)
string(LENGTH "${qt_contents}" qt_len)
if(x11_len EQUAL 0)
    message(FATAL_ERROR "ui_x11.log is EMPTY (backend failed to write?)")
endif()
if(qt_len EQUAL 0)
    message(FATAL_ERROR "ui_qt.log is EMPTY (backend failed to write?)")
endif()
if(NOT x11_contents STREQUAL qt_contents)
    message(FATAL_ERROR
        "X11/Qt UI dual-run mismatch:\n--- ui_x11.log ---\n${x11_contents}\n--- ui_qt.log ---\n${qt_contents}")
endif()

message(STATUS "X11/Qt UI dual-run: semantic logs byte-identical")
