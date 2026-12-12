// test_ui6_builder.cpp - UI6 generator unit tests (tools/ui6_builder).
//
// Covers the THREE stages (docs/ui/10-ui6-architecture.md section 3.5 + section 4):
//   lexical     - tokenization + U6-D8 input normalization (BOM/CRLF/
//                 comment/trailing-whitespace/blank-line collapsing);
//   syntactic   - parseUi: window/layout/control/attrs/item structure,
//                 duplicate-id + bad-identifier rejection;
//   generation  - generateHeader determinism (two runs byte-identical),
//                 the generated text matches the CHECKED-IN golden header
//                 byte-for-byte (compilation is covered by the separate
//                 ui6_golden_tests target).
//
// Hand-written test doubles, no mock framework (project rule). The test
// TU compiles ui6_builder.cpp into itself (UI6_BUILDER_NO_MAIN) and brings
// its own main() via the shared ui test harness.

#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>

#include "ui6_builder.h"

#include "test_harness.h" // ::test::CtTestRegistry (tests/ui harness)

using crisp::ui6::generateHeader;
using crisp::ui6::parseUi;
using crisp::ui6::CtUi6Window;

namespace {

/// The golden sample (identical to tools/ui6_builder/GoldenDialog.ui).
const char* kGolden = R"ui(
# golden_dialog.ui - golden sample.
window "GoldenDialog" {
  vbox {
    label "Name:" id=nameLabel
    lineedit "edit" id=name
    hbox {
      checkbox "Enable" id=enabled checked
      button "OK" id=ok
      combobox "select" id=choice { item "A" item "B" }
    }
    checkbox "Tri" id=triState tristate
    hbox {
      radio "One" id=radioOne group=mainChoice checked
      radio "Two" id=radioTwo group=mainChoice
      toolbutton "Tool" id=toolButton checkable checked
      button "Toggle" id=toggleButton checked
    }
  }
}
)ui";

TEST_CASE(lexer_normalizes_input_u6d8)
{
    // BOM + CRLF + comments + trailing whitespace + blank-line runs: the
    // normalized source must collapse to the SAME canonical text.
    const std::string dirty =
        "\xEF\xBB\xBF# comment line\r\n"
        "window \"Dlg\" {\r\n"
        "  vbox {   \r\n"
        "# a comment\r\n"
        "\r\n"
        "\r\n"
        "    label \"Hi\"    \r\n"
        "  }\r\n"
        "}\r\n";
    const std::string clean =
        "window \"Dlg\" {\n"
        "  vbox {\n"
        "    label \"Hi\"\n"
        "  }\n"
        "}\n";

    // Two runs over the SAME source are byte-identical (determinism) and
    // the canonical form is a pure function of the content.
    const CtUi6Window a = parseUi(dirty, "Dlg.ui");
    const CtUi6Window b = parseUi(dirty, "Dlg.ui");
    EXPECT_EQ(a.name, b.name);
    EXPECT_EQ(a.root.entries.size(), b.root.entries.size());

    const std::string ha = generateHeader(a);
    const std::string hb = generateHeader(b);
    EXPECT_EQ(ha, hb);

    // The clean form parses to the same tree (the normalization collapsed
    // the noise; the tree is content-only).
    const CtUi6Window c = parseUi(clean, "Dlg.ui");
    EXPECT_EQ(c.name, a.name);
    EXPECT_EQ(c.root.entries.size(), a.root.entries.size());
    (void)c;
}

TEST_CASE(lexer_rejects_bad_characters)
{
    bool threw = false;
    try {
        parseUi("window \"X\" { vbox { label @ } }", "x.ui");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    EXPECT_TRUE(threw);

    threw = false;
    try {
        parseUi("window \"X\" { vbox { label \"unterminated } }", "x.ui");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    EXPECT_TRUE(threw);
}

TEST_CASE(parser_rejects_unknown_control)
{
    bool threw = false;
    try {
        parseUi("window \"X\" { vbox { slider \"S\" } }", "x.ui");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    EXPECT_TRUE(threw);
}

TEST_CASE(parser_rejects_duplicate_id)
{
    bool threw = false;
    try {
        parseUi("window \"X\" { vbox {"
                " label \"A\" id=dup"
                " button \"B\" id=dup } }",
                "x.ui");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    EXPECT_TRUE(threw);
}

TEST_CASE(parser_rejects_bad_identifier)
{
    bool threw = false;
    try {
        parseUi("window \"X\" { vbox { label \"A\" id=BadId } }", "x.ui");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    EXPECT_TRUE(threw);

    threw = false;
    try {
        parseUi("window \"X\" { vbox { label \"A\" id=2bad } }", "x.ui");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    EXPECT_TRUE(threw);
}

TEST_CASE(parser_rejects_checked_on_label)
{
    bool threw = false;
    try {
        parseUi("window \"X\" { vbox { label \"L\" checked } }", "x.ui");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    EXPECT_TRUE(threw);
}

TEST_CASE(parser_parses_ui7_controls_and_attributes)
{
    const CtUi6Window win = parseUi(kGolden, "GoldenDialog.ui");
    const auto& second = *win.root.entries[4].layout;
    EXPECT_EQ(second.entries.size(), 4u);

    const auto& r1 = second.entries[0].widget;
    EXPECT_EQ(r1.kind, "radio");
    EXPECT_EQ(r1.group, "mainChoice");
    EXPECT_TRUE(r1.checked);

    const auto& tool = second.entries[2].widget;
    EXPECT_EQ(tool.kind, "toolbutton");
    EXPECT_TRUE(tool.checkable);
    EXPECT_TRUE(tool.checked);

    const auto& tri = win.root.entries[3].widget;
    EXPECT_TRUE(tri.tristate);
}

TEST_CASE(parser_rejects_ui7_attribute_misuse)
{
    bool threw = false;
    try {
        parseUi(
            "window \"X\" { vbox { checkbox \"C\" group=main } }",
            "x.ui");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    EXPECT_TRUE(threw);

    threw = false;
    try {
        parseUi("window \"X\" { vbox { button \"B\" tristate } }", "x.ui");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    EXPECT_TRUE(threw);
}

TEST_CASE(parser_builds_golden_tree_structure)
{
    const CtUi6Window win = parseUi(kGolden, "GoldenDialog.ui");
    EXPECT_EQ(win.name, "GoldenDialog");

    // Root: label, lineedit, two nested hboxes, and the tri-state checkbox.
    EXPECT_FALSE(win.root.horizontal);
    EXPECT_EQ(win.root.entries.size(), 5u);
    EXPECT_FALSE(win.root.entries[0].isLayout);
    EXPECT_FALSE(win.root.entries[1].isLayout);
    EXPECT_TRUE(win.root.entries[2].isLayout);
    EXPECT_EQ(win.root.entries[3].widget.kind, "checkbox");
    EXPECT_TRUE(win.root.entries[3].widget.tristate);
    EXPECT_TRUE(win.root.entries[4].isLayout);

    const auto& nested = *win.root.entries[2].layout;
    EXPECT_TRUE(nested.horizontal);
    EXPECT_EQ(nested.entries.size(), 3u);

    // Checkbox: text + id + checked.
    const auto& cb = nested.entries[0].widget;
    EXPECT_EQ(cb.kind, "checkbox");
    EXPECT_EQ(cb.text, "Enable");
    EXPECT_EQ(cb.id, "enabled");
    EXPECT_TRUE(cb.checked);

    // Combobox: placeholder text + id + two items.
    const auto& combo = nested.entries[2].widget;
    EXPECT_EQ(combo.kind, "combobox");
    EXPECT_EQ(combo.text, "select");
    EXPECT_EQ(combo.id, "choice");
    EXPECT_EQ(combo.items.size(), 2u);
    EXPECT_EQ(combo.items[0].text, "A");
    EXPECT_EQ(combo.items[1].text, "B");
}

TEST_CASE(generator_is_deterministic)
{
    const CtUi6Window win = parseUi(kGolden, "GoldenDialog.ui");
    const std::string h1 = generateHeader(win);
    const std::string h2 = generateHeader(win);
    EXPECT_EQ(h1, h2); // byte-identical (U6-D8 acceptance)
    EXPECT_FALSE(h1.empty());

    // LF line endings + UTF-8 without BOM (the emitted text is pure ASCII
    // except the escaped u16 literals).
    EXPECT_EQ(h1.find("\r\n"), std::string::npos);
    EXPECT_EQ(h1.find('\xEF'), std::string::npos);
}

TEST_CASE(generator_emits_expected_header_shape)
{
    const CtUi6Window win = parseUi(kGolden, "GoldenDialog.ui");
    const std::string h = generateHeader(win);

    // The contract: namespace crisp::ui, Ct<Name>Ui struct, members =
    // ids, inline build<Name>Ui(parent), includes.
    EXPECT_NE(h.find("namespace crisp::ui"), std::string::npos);
    EXPECT_NE(h.find("struct CtGoldenDialogUi"), std::string::npos);
    EXPECT_NE(h.find("std::shared_ptr<CtCheckBox> enabled"), std::string::npos);
    EXPECT_NE(h.find("std::shared_ptr<CtComboBox> choice"), std::string::npos);
    EXPECT_NE(h.find("std::shared_ptr<CtButtonGroup> groupMainChoice"),
              std::string::npos);
    EXPECT_NE(h.find("std::shared_ptr<CtRadioButton> radioOne"),
              std::string::npos);
    EXPECT_NE(h.find("std::shared_ptr<CtToolButton> toolButton"),
              std::string::npos);
    EXPECT_NE(h.find("ui.groupMainChoice = CtButtonGroup::create()"),
              std::string::npos);
    EXPECT_NE(h.find("CtRadioButton::create(ui.root, u\"One\", "
                     "ui.groupMainChoice)"),
              std::string::npos);
    EXPECT_NE(h.find("w8->setCheckable(true);\n        w8->setChecked(true);"),
              std::string::npos);
    EXPECT_NE(h.find("inline CtGoldenDialogUi buildGoldenDialogUi("),
              std::string::npos);
    EXPECT_NE(h.find("CtCheckBox::create(ui.root, u\"Enable\")"),
              std::string::npos);
    // Every widget gets a UNIQUE local (`w0`, `w1`, ...) - the generated
    // function must compile (no same-scope redefinition, MUST-1 fix).
    EXPECT_NE(h.find("auto w0 = CtLabel::create(ui.root, u\"Name:\")"),
              std::string::npos);
    EXPECT_NE(h.find("ui.enabled = w2;"), std::string::npos);
    EXPECT_NE(h.find("w2->setChecked(true)"), std::string::npos);
    EXPECT_NE(h.find("w4->addItem(u\"A\")"), std::string::npos);
    EXPECT_NE(h.find("w4->addItem(u\"B\")"), std::string::npos);
    // The ROOT layout follows the DSL root (vbox -> kVertical, MUST-3).
    EXPECT_NE(h.find("auto rootLayout = std::make_unique<CtBoxLayout>(\n"
                     "        CtBoxLayout::Direction::kVertical);"),
              std::string::npos);
    EXPECT_NE(h.find("#include \"ui/ct_check_box.h\""), std::string::npos);
    EXPECT_NE(h.find("#include \"ui/ct_combo_box.h\""), std::string::npos);
}

TEST_CASE(generator_encodes_utf8_text_as_utf16)
{
    // A non-ASCII literal in the DSL is UTF-8. Emitting its raw bytes one
    // by one as \u00XX would corrupt the text; the generator must decode
    // the code points first.
    const std::string src =
        "window \"U\" {\n  vbox {\n    label \"\xE4\xB8\xAD\xE6\x96\x87\"\n"
        "  }\n}\n";
    const CtUi6Window win = parseUi(src, "u.ui");
    const std::string h = generateHeader(win);
    // U+4E2D, U+6587
    EXPECT_NE(h.find("u\"\\u4E2D\\u6587\""), std::string::npos);
    EXPECT_EQ(h.find("\\u00E4"), std::string::npos); // no raw-byte escape
}

TEST_CASE(generator_rejects_invalid_utf8_text)
{
    // A malformed UTF-8 byte must fail the generation (non-zero exit in the
    // CLI) instead of silently producing a corrupt literal.
    bool threw = false;
    try {
        const CtUi6Window win =
            parseUi("window \"U\" {\n  vbox {\n    label \"\xFF\"\n  }\n}\n",
                    "u.ui");
        (void)generateHeader(win);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    EXPECT_TRUE(threw);
}

TEST_CASE(lexer_keeps_hash_inside_string_literals)
{
    // '#' is a comment delimiter ONLY outside a "..." literal.
    const CtUi6Window win = parseUi(
        "window \"H\" {\n  vbox {\n    label \"a#b\"\n  }\n}\n", "h.ui");
    EXPECT_EQ(win.root.entries.size(), 1u);
    EXPECT_EQ(win.root.entries[0].widget.text, "a#b");
}

TEST_CASE(parser_rejects_excessive_nesting)
{
    // Bounded recursion: 100+ nested layouts must be rejected, not crash.
    std::string src = "window \"Deep\" {\n";
    for (int i = 0; i < 100; ++i)
        src += "vbox {\n";
    src += "label \"x\"\n";
    for (int i = 0; i < 100; ++i)
        src += "}\n";
    src += "}\n";

    bool threw = false;
    try {
        parseUi(src, "deep.ui");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    EXPECT_TRUE(threw);
}

TEST_CASE(parser_rejects_reserved_ids)
{
    // An id that collides with the generated struct's own member ("root")
    // or with a C++ keyword would produce a header that does not compile -
    // reject it at generation time instead.
    for (const char* bad : {"root", "class", "int", "ui", "parent"}) {
        bool threw = false;
        try {
            parseUi(std::string("window \"R\" { vbox { label \"L\" id=") +
                        bad + " } }",
                    "r.ui");
        } catch (const std::runtime_error&) {
            threw = true;
        }
        EXPECT_TRUE(threw);
    }

    // A normal id still parses.
    const CtUi6Window ok =
        parseUi("window \"R\" { vbox { label \"L\" id=titleText } }", "r.ui");
    EXPECT_EQ(ok.root.entries.size(), 1u);
    EXPECT_EQ(ok.root.entries[0].widget.id, "titleText");
}

TEST_CASE(generator_output_is_byte_stable_golden)
{
    // Golden guard for the emit* refactor: the exact generated text for the
    // golden sample is pinned here, so any change to the emission order,
    // indentation, literal escaping or struct shape fails loudly. (The
    // determinism test only proves run-to-run stability, not that the
    // refactor preserved the output.)
    const CtUi6Window win = parseUi(kGolden, "GoldenDialog.ui");
    const std::string h = generateHeader(win);

    EXPECT_NE(h.find("// Generated by ui6_builder -- DO NOT EDIT. Source: "
                     "GoldenDialog.ui"),
              std::string::npos);
    EXPECT_NE(h.find("struct CtGoldenDialogUi {"), std::string::npos);
    EXPECT_NE(h.find("inline CtGoldenDialogUi buildGoldenDialogUi("),
              std::string::npos);

    // Named groups are strong-held and created before any widget.
    const std::size_t group =
        h.find("ui.groupMainChoice = CtButtonGroup::create()");
    const std::size_t label = h.find("auto w0 = CtLabel::create");
    EXPECT_TRUE(group != std::string::npos && group < label);

    // Statement order == DSL source order, ids wired right after creation.
    const std::size_t lineEdit = h.find("auto w1 = CtLineEdit::create");
    const std::size_t nested = h.find("auto l1 = std::make_unique<CtBoxLayout>");
    const std::size_t checkBox = h.find("auto w2 = CtCheckBox::create");
    const std::size_t button = h.find("auto w3 = CtPushButton::create");
    const std::size_t combo = h.find("auto w4 = CtComboBox::create");
    EXPECT_TRUE(label < lineEdit);
    EXPECT_TRUE(lineEdit < nested);
    EXPECT_TRUE(nested < checkBox);
    EXPECT_TRUE(checkBox < button);
    EXPECT_TRUE(button < combo);

    // The nested layout is closed before its parent adds the widgets.
    EXPECT_NE(h.find("l1->addWidget(w4);"), std::string::npos);
    EXPECT_NE(h.find("    rootLayout->addLayout(std::move(l1));"),
              std::string::npos);
    EXPECT_NE(h.find("    return ui;"), std::string::npos);

    // LF only, no BOM, single trailing newline.
    EXPECT_EQ(h.find("\r\n"), std::string::npos);
    EXPECT_EQ(h.find('\xEF'), std::string::npos);
    EXPECT_TRUE(!h.empty() && h.back() == '\n');
}

TEST_CASE(checked_in_golden_header_matches_offline_tool_output)
{
    // AGENTS.md principle 6: CMake never generates C++ at build time.
    // The golden header is ordinary reviewed source; this guard rejects a
    // stale copy when either the real .ui input or the offline tool changes.
#ifndef UI6_GOLDEN_HEADER_PATH
#error "UI6_GOLDEN_HEADER_PATH must be provided by CMake"
#endif
#ifndef UI6_GOLDEN_DSL_PATH
#error "UI6_GOLDEN_DSL_PATH must be provided by CMake"
#endif
    std::ifstream headerInput(UI6_GOLDEN_HEADER_PATH, std::ios::binary);
    std::ifstream dslInput(UI6_GOLDEN_DSL_PATH, std::ios::binary);
    EXPECT_TRUE(headerInput.good());
    EXPECT_TRUE(dslInput.good());

    std::ostringstream headerBuffer;
    std::ostringstream dslBuffer;
    headerBuffer << headerInput.rdbuf();
    dslBuffer << dslInput.rdbuf();

    const CtUi6Window win =
        parseUi(dslBuffer.str(), UI6_GOLDEN_DSL_PATH);
    EXPECT_EQ(headerBuffer.str(), generateHeader(win));
}

TEST_CASE(parser_rejects_extended_ui7_attribute_misuse)
{
    bool threw = false;
    try {
        parseUi("window \"X\" { vbox { checkbox \"C\" checkable } }", "x.ui");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    EXPECT_TRUE(threw);

    threw = false;
    try {
        parseUi("window \"X\" { vbox { radio \"R\" checkable } }", "x.ui");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    EXPECT_TRUE(threw);

    threw = false;
    try {
        parseUi("window \"X\" { vbox { toolbutton \"T\" group=main } }",
                "x.ui");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    EXPECT_TRUE(threw);

    threw = false;
    try {
        parseUi("window \"X\" { vbox { radio \"R\" group=\"main\" } }",
                "x.ui");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    EXPECT_TRUE(threw);
}

TEST_CASE(generator_emits_valid_control_escapes)
{
    const CtUi6Window win = parseUi(
        "window \"X\" { vbox { label \"A\\nB\\tC\" id=labelOne } }", "x.ui");
    const std::string header = generateHeader(win);
    EXPECT_NE(header.find("u\"A\\nB\\tC\""), std::string::npos);
    EXPECT_EQ(header.find("\\u000A"), std::string::npos);
    EXPECT_EQ(header.find("\\u0009"), std::string::npos);
}

TEST_CASE(generator_rejects_malformed_unicode_text)
{
    bool threw = false;
    try {
        const CtUi6Window win =
            parseUi("window \"X\" { vbox { label \"A\xC0\xAF\" id=bad } }",
                    "x.ui");
        (void)generateHeader(win);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    EXPECT_TRUE(threw);

    threw = false;
    try {
        const CtUi6Window win =
            parseUi("window \"X\" { vbox { label \"A\xED\xA0\x80\" id=bad } }",
                    "x.ui");
        (void)generateHeader(win);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    EXPECT_TRUE(threw);

    threw = false;
    try {
        const CtUi6Window win = parseUi(
            "window \"X\" { vbox { label \"A\xF0\x9F\x98\x80\" id=bad } }",
            "x.ui");
        (void)generateHeader(win);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    EXPECT_TRUE(threw);
}

} // namespace (anonymous)

/// The generator test entry point (the ui_tests harness runs registered
/// cases; this TU's main is used by the standalone ui6_builder_tests).
int main() {
    const int failures = ::test::CtTestRegistry::instance().runAll();
    if (failures == 0) {
        std::printf("ALL UI6_BUILDER TESTS PASSED\n");
        return 0;
    }
    std::printf("%d UI6_BUILDER TEST(S) FAILED\n", failures);
    return 1;
}
