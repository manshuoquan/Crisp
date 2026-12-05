# compare_logs.cmake — dual-run verification comparator (M3, §6.2).
#
# Part of the CRISP project. Compares the log files written by the two
# dual-run backends (qt.log vs bridge.log) byte-for-byte and verifies both
# match the fixed expected trace. Backend exit codes are checked separately by
# ctest via the DEPENDS fixture. Runs as a CMake script:
# `cmake -P compare_logs.cmake` from the build directory of tests/bridge.

# Locate the log files relative to the current working directory (the
# tests/bridge build directory when driven by ctest — both backends ran
# there with --log=qt.log / --log=bridge.log).
set(qt_log "${CMAKE_CURRENT_BINARY_DIR}/qt.log")
set(bridge_log "${CMAKE_CURRENT_BINARY_DIR}/bridge.log")

# In `cmake -P` mode CMAKE_CURRENT_BINARY_DIR is the current working
# directory, which ctest sets to the tests/bridge build dir via
# WORKING_DIRECTORY in tests/bridge/CMakeLists.txt.

if(NOT EXISTS "${qt_log}")
    message(FATAL_ERROR "qt.log not found at ${qt_log}")
endif()
if(NOT EXISTS "${bridge_log}")
    message(FATAL_ERROR "bridge.log not found at ${bridge_log}")
endif()

# Fixed event trace from §6.2: 3 mouse moves, 2 keys, one timeout.
# K 65 / K 66 are Qt::Key_A (0x41) / Qt::Key_B (0x42) as decimal ints.
set(expected_trace [=[M 10 20
M 30 40
M 50 60
K 65
K 66
T
]=])

file(READ "${qt_log}" qt_contents)
file(READ "${bridge_log}" bridge_contents)

if(NOT qt_contents STREQUAL expected_trace)
    message(FATAL_ERROR
        "qt.log does not match the expected trace:\n--- actual ---\n${qt_contents}--- expected ---\n${expected_trace}")
endif()
if(NOT bridge_contents STREQUAL expected_trace)
    message(FATAL_ERROR
        "bridge.log does not match the expected trace:\n--- actual ---\n${bridge_contents}--- expected ---\n${expected_trace}")
endif()

# Byte-for-byte comparison (kept explicit per §6.2 even though both files are
# validated against the same golden trace above).
if(NOT qt_contents STREQUAL bridge_contents)
    message(FATAL_ERROR
        "Dual-run mismatch:\n--- qt.log ---\n${qt_contents}\n--- bridge.log ---\n${bridge_contents}")
endif()

message(STATUS "dual-run: log files byte-identical and match golden trace (6 lines)")
