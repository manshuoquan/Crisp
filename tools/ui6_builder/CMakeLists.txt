# ---------------------------------------------------------------------------
# UI6 declarative-UI OFFLINE tool (tools/ui6_builder).
#
# A small C++17 host executable that compiles a line-based .ui DSL into a
# native C++ header (<Name>_ui_builder.h) when a developer runs it manually.
# CMake NEVER generates C++ sources at build time (AGENTS.md principle 6).
# The golden result is checked in as an ordinary source file and audited like
# any other C++ header (docs/ui/10-ui6-architecture.md §3.5, U6-D1/D16).
# ---------------------------------------------------------------------------
add_executable(ui6_builder
    ui6_builder.cpp
    ui6_builder.h
)
target_compile_features(ui6_builder PRIVATE cxx_std_17)

# ---------------------------------------------------------------------------
# ui6_builder unit tests: a separate target that links the GENERATOR
# sources directly (no library split — the generator is a single TU, so
# the test compiles ui6_builder.cpp into itself with UI6_BUILDER_NO_MAIN
# defined and brings its own main; pure C++17, no Qt). The checked-in
# golden header path is injected so the test can reject a stale artifact.
# ---------------------------------------------------------------------------
add_executable(ui6_builder_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/ui6_builder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui6_builder.cpp
)
target_compile_definitions(ui6_builder_tests PRIVATE
    UI6_BUILDER_NO_MAIN
    UI6_GOLDEN_HEADER_PATH="${CMAKE_CURRENT_SOURCE_DIR}/GoldenDialog_ui_builder.h"
    UI6_GOLDEN_DSL_PATH="${CMAKE_CURRENT_SOURCE_DIR}/GoldenDialog.ui"
)
target_include_directories(ui6_builder_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/event)
target_compile_features(ui6_builder_tests PRIVATE cxx_std_17)
if(MINGW)
    # MinGW 8.1 (32-bit) can exhaust its heap on this single-TU harness.
    target_compile_options(ui6_builder_tests PRIVATE -O0)
    target_link_options(ui6_builder_tests PRIVATE -mconsole)
endif()
add_test(NAME ui6_builder_tests COMMAND ui6_builder_tests)

# ---------------------------------------------------------------------------
# Golden-sample integration test (§4 acceptance): the CHECKED-IN header
# must COMPILE and BUILD the tree. It is an ordinary source file; there is no
# add_custom_command and no generated-header include directory.
# ---------------------------------------------------------------------------
add_executable(ui6_golden_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_golden_generated.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/GoldenDialog_ui_builder.h
)
target_include_directories(ui6_golden_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/event)
target_link_libraries(ui6_golden_tests PRIVATE
    crisp::ui)
target_compile_features(ui6_golden_tests PRIVATE cxx_std_17)
if(MINGW)
    target_compile_options(ui6_golden_tests PRIVATE -O0)
    target_link_options(ui6_golden_tests PRIVATE -mconsole)
endif()
add_test(NAME ui6_golden_tests COMMAND ui6_golden_tests)
