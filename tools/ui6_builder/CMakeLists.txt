# ---------------------------------------------------------------------------
# UI6 declarative-UI builder tool (host generator).
#
# A small C++17 host executable that compiles a line-based .ui DSL into a
# native C++ header (<Name>_ui_builder.h) — the uic idea WITHOUT runtime
# parsing (docs/ui/10-ui6-architecture.md §3.5, U6-D1/D2). Pure C++17,
# zero Qt/Win32 dependency.
# ---------------------------------------------------------------------------
add_executable(ui6_builder
    ui6_builder.cpp
    ui6_builder.h
)
target_compile_features(ui6_builder PRIVATE cxx_std_17)

# ---------------------------------------------------------------------------
# Generation rule (docs/ui/10-ui6-architecture.md §4): every .ui source
# listed below is compiled by the host generator into a
# <Name>_ui_builder.h header inside the BUILD directory (the tests TU
# includes the generated header; the golden sample exercises the full
# parse -> generate -> compile -> build-tree loop). Any parse/generation
# error fails the build (the generator exits non-zero, §3.5 contract).
# ---------------------------------------------------------------------------
set(UI6_DSL_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/GoldenDialog.ui
)
set(UI6_GENERATED_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated)

foreach(ui_file ${UI6_DSL_SOURCES})
    get_filename_component(ui_base ${ui_file} NAME_WE)
    # CONTRACT: the .ui file name equals the window name declared inside it
    # (GoldenDialog.ui declares window "GoldenDialog"). The generator is
    # invoked with the EXACT output path and verifies that the path stem
    # matches the window name, so this OUTPUT can never silently diverge
    # from the file the tool actually writes.
    set(generated_header ${UI6_GENERATED_DIR}/${ui_base}_ui_builder.h)
    add_custom_command(
        OUTPUT ${generated_header}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${UI6_GENERATED_DIR}
        COMMAND ui6_builder ${ui_file} ${generated_header}
        DEPENDS ${ui_file} ui6_builder
        COMMENT "ui6_builder: generating ${ui_base}_ui_builder.h"
        VERBATIM
    )
    add_custom_target(ui6_generate_${ui_base} DEPENDS ${generated_header})
endforeach()

# The golden generated header (produced at BUILD time by the rule above) —
# expose it to the test target via an INTERFACE include directory.
add_library(ui6_generated_headers INTERFACE)
target_include_directories(ui6_generated_headers INTERFACE
    ${UI6_GENERATED_DIR})
add_dependencies(ui6_generated_headers ui6_generate_GoldenDialog)

# ---------------------------------------------------------------------------
# ui6_builder unit tests: a separate target that links the GENERATOR
# sources directly (no library split — the generator is a single TU, so
# the test compiles ui6_builder.cpp into itself with UI6_BUILDER_NO_MAIN
# defined and brings its own main; pure C++17, no Qt).
# ---------------------------------------------------------------------------
add_executable(ui6_builder_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/ui6_builder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui6_builder.cpp
)
target_compile_definitions(ui6_builder_tests PRIVATE UI6_BUILDER_NO_MAIN)
target_include_directories(ui6_builder_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/event)
target_compile_features(ui6_builder_tests PRIVATE cxx_std_17)
if(MINGW)
    target_link_options(ui6_builder_tests PRIVATE -mconsole)
endif()
add_test(NAME ui6_builder_tests COMMAND ui6_builder_tests)

# ---------------------------------------------------------------------------
# Golden-sample integration test (§4 acceptance: the generated header must
# COMPILE and BUILD the tree). Links crisp::ui + the generated-header
# include directory (produced by the generation rule above).
# ---------------------------------------------------------------------------
add_executable(ui6_golden_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_golden_generated.cpp
)
target_include_directories(ui6_golden_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/event)
target_link_libraries(ui6_golden_tests PRIVATE
    crisp::ui
    ui6_generated_headers)
add_dependencies(ui6_golden_tests ui6_generate_GoldenDialog)
target_compile_features(ui6_golden_tests PRIVATE cxx_std_17)
if(MINGW)
    target_link_options(ui6_golden_tests PRIVATE -mconsole)
endif()
add_test(NAME ui6_golden_tests COMMAND ui6_golden_tests)

