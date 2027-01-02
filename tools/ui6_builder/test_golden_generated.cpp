// test_golden_generated.cpp - golden-sample checked-in header test
// (UI6 section 4 acceptance: the audited C++ header must compile and
// build the whole tree).
//
// This TU includes GoldenDialog_ui_builder.h as an ORDINARY source header
// checked into tools/ui6_builder/. CMake performs no code generation; the
// offline ui6_builder tool is only a developer aid, and the test in
// test_ui6_builder.cpp pins this header to the tool's byte-exact output.
// The tree is built and its structure, ids, texts, checked state and item
// lists are asserted.
//
// Hand-written test doubles, no mock framework (project rule).

#include <cstdio>
#include <memory>

#include "ui/ct_widget_base.h"
#include "ui/ct_check_box.h"
#include "ui/ct_combo_box.h"
#include "ui/ct_label.h"
#include "ui/ct_frame.h"
#include "ui/ct_group_box.h"
#include "ui/ct_line_edit.h"
#include "ui/ct_progress_bar.h"
#include "ui/ct_push_button.h"
#include "ui/ct_slider.h"

#include "GoldenDialog_ui_builder.h" // ordinary checked-in source

#include "test_harness.h"

using crisp::ui::CtCheckBox;
using crisp::ui::CtComboBox;
using crisp::ui::CtFrame;
using crisp::ui::CtGroupBox;
using crisp::ui::CtLabel;
using crisp::ui::CtLineEdit;
using crisp::ui::CtProgressBar;
using crisp::ui::CtPushButton;
using crisp::ui::CtSlider;
using crisp::ui::CtWidgetBase;

namespace {

TEST_CASE(golden_header_builds_the_described_tree)
{
    auto parent = CtWidgetBase::create();
    const crisp::ui::CtGoldenDialogUi ui =
        crisp::ui::buildGoldenDialogUi(parent);

    // The tree root + the strong id references are populated.
    EXPECT_TRUE(ui.root != nullptr);
    EXPECT_TRUE(ui.nameLabel != nullptr);
    EXPECT_TRUE(ui.name != nullptr);
    EXPECT_TRUE(ui.enabled != nullptr);
    EXPECT_TRUE(ui.ok != nullptr);
    EXPECT_TRUE(ui.choice != nullptr);

    // Widget texts (from the DSL literals).
    EXPECT_EQ(ui.nameLabel->text(), u"Name:");
    EXPECT_EQ(ui.name->text(), u"edit");
    EXPECT_EQ(ui.enabled->text(), u"Enable");
    EXPECT_EQ(ui.ok->text(), u"OK");

    // The checkbox starts CHECKED (the DSL `checked` attribute).
    EXPECT_TRUE(ui.enabled->isChecked());

    // The combo carries its items + placeholder.
    EXPECT_EQ(ui.choice->itemCount(), 2);
    EXPECT_EQ(ui.choice->itemText(0), u"A");
    EXPECT_EQ(ui.choice->itemText(1), u"B");
    EXPECT_EQ(ui.choice->currentIndex(), -1); // nothing selected yet

    // All id'd widgets are children of the generated root (the tree is
    // structurally intact: each strong ref's parent is the root).
    EXPECT_EQ(ui.nameLabel->parent().lock(), ui.root);
    EXPECT_EQ(ui.name->parent().lock(), ui.root);
    EXPECT_EQ(ui.enabled->parent().lock(), ui.root);
    EXPECT_EQ(ui.ok->parent().lock(), ui.root);
    EXPECT_EQ(ui.choice->parent().lock(), ui.root);

    // UI8 W1-b atomic controls (DSL attributes -> public setters).
    EXPECT_TRUE(ui.divider != nullptr);
    EXPECT_EQ(ui.divider->shape(), CtFrame::Shape::kHLine);
    EXPECT_EQ(ui.divider->lineWidth(), 2);
    EXPECT_TRUE(ui.options != nullptr);
    EXPECT_TRUE(ui.options->isCheckable());
    EXPECT_EQ(ui.options->title(), u"Options");
    EXPECT_TRUE(ui.volume != nullptr);
    EXPECT_EQ(ui.volume->minimum(), 0);
    EXPECT_EQ(ui.volume->maximum(), 50);
    EXPECT_EQ(ui.volume->value(), 25);
    EXPECT_EQ(ui.volume->orientation(),
              crisp::ui::CtAbstractSlider::Orientation::kHorizontal);
    EXPECT_TRUE(ui.progress != nullptr);
    EXPECT_EQ(ui.progress->value(), 75);
    EXPECT_FALSE(ui.progress->isTextVisible());

    // The combo's drop rows are its children (U6-D5: children, not a
    // platform popup).
    EXPECT_EQ(ui.choice->children().size(), 2u);
}

TEST_CASE(golden_header_is_rebuildable_and_idempotent)
{
    // Building the same tree twice yields the same structure (the
    // generated builder is a pure constructor, no hidden state).
    auto p1 = CtWidgetBase::create();
    auto p2 = CtWidgetBase::create();
    const auto u1 = crisp::ui::buildGoldenDialogUi(p1);
    const auto u2 = crisp::ui::buildGoldenDialogUi(p2);

    EXPECT_NE(u1.root.get(), u2.root.get());
    EXPECT_EQ(u1.enabled->isChecked(), u2.enabled->isChecked());
    EXPECT_EQ(u1.choice->itemCount(), u2.choice->itemCount());
    EXPECT_EQ(u1.choice->itemText(0), u2.choice->itemText(0));
    EXPECT_EQ(u1.volume->value(), u2.volume->value());
    EXPECT_EQ(u1.divider->lineWidth(), u2.divider->lineWidth());
}

} // namespace (anonymous)

/// Golden checked-in-header test entry point (standalone binary: this TU
/// brings its own main; the harness registry drives the cases).
int main() {
    const int failures = ::test::CtTestRegistry::instance().runAll();
    if (failures == 0) {
        std::printf("ALL UI6 CHECKED-IN GOLDEN TESTS PASSED\n");
        return 0;
    }
    std::printf("%d UI6 GOLDEN TEST(S) FAILED\n", failures);
    return 1;
}
