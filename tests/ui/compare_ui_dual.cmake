# compare_ui_dual.cmake — widget-tree dual-run comparator (UI3 O4, §17).
#
# Part of the CRISP project. Compares the semantic-event logs written by
# the two UI dual-run backends (ui_win32.log vs ui_qt.log) byte-for-byte.
# Runs as a CMake script: `cmake -P compare_ui_dual.cmake` from the build
# directory of tests/ui (where both backends ran via ctest, with
# WORKING_DIRECTORY set and DEPENDS fixture order).
#
# ctest fixture semantics: dual_run_ui_win32 / dual_run_ui_qt MUST have
# run before this script (set_tests_properties DEPENDS in CMakeLists.txt).

set(win32_log "${CMAKE_CURRENT_BINARY_DIR}/ui_win32.log")
set(qt_log "${CMAKE_CURRENT_BINARY_DIR}/ui_qt.log")

# When run via `cmake -P` (no project context) CMAKE_CURRENT_BINARY_DIR is
# empty; the working directory IS the tests/ui build dir.
if(NOT win32_log OR NOT qt_log)
    set(win32_log "ui_win32.log")
    set(qt_log "ui_qt.log")
endif()

if(NOT EXISTS "${win32_log}")
    message(FATAL_ERROR "ui_win32.log not found at ${win32_log}")
endif()
if(NOT EXISTS "${qt_log}")
    message(FATAL_ERROR "ui_qt.log not found at ${qt_log}")
endif()

# Authoritative 19-line golden from docs/ui/09 section 4. This is the ONLY
# golden source; both backends must match it before they are compared with
# each other, so two identically wrong logs cannot pass.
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

# WARN-3 fix: an EMPTY log is a failure (the backend removed its stale log
# then failed to write — an empty-vs-empty byte match would be a false green).
file(READ "${win32_log}" win32_contents)
file(READ "${qt_log}" qt_contents)
string(LENGTH "${win32_contents}" win32_len)
string(LENGTH "${qt_contents}" qt_len)
if(win32_len EQUAL 0)
    message(FATAL_ERROR "ui_win32.log is EMPTY (backend failed to write?)")
endif()
if(qt_len EQUAL 0)
    message(FATAL_ERROR "ui_qt.log is EMPTY (backend failed to write?)")
endif()
if(NOT win32_contents STREQUAL golden_trace)
    message(FATAL_ERROR
        "ui_win32.log does not match golden trace:\n--- actual ---\n${win32_contents}\n--- expected ---\n${golden_trace}")
endif()
if(NOT qt_contents STREQUAL golden_trace)
    message(FATAL_ERROR
        "ui_qt.log does not match golden trace:\n--- actual ---\n${qt_contents}\n--- expected ---\n${golden_trace}")
endif()
if(NOT win32_contents STREQUAL qt_contents)
    message(FATAL_ERROR
        "UI dual-run mismatch:\n--- ui_win32.log ---\n${win32_contents}\n--- ui_qt.log ---\n${qt_contents}")
endif()

message(STATUS "ui dual-run: both logs byte-identical to the 19-line golden")
