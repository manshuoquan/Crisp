#pragma once

// ui6_builder.h - UI6 declarative-UI generator public interface (tools/).
//
// The generator is an OFFLINE HOST tool: a developer runs it manually; it
// parses a line-based .ui DSL and emits a native C++ header
// (<Name>_ui_builder.h) that is reviewed and committed as ordinary source.
// CMake never runs it (no build-time code generation - U6-D1/D16). It builds
// the described widget tree through the EXISTING crisp::ui public APIs
// (no moc/qmake, no runtime DSL).
//
// Part of the CRISP project. Pure C++17, zero Qt/Win32 dependency.

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace crisp::ui6 {

/// One generated item row (a DSL `item "text"` entry under a combobox).
struct CtUi6Item {
    std::string text; ///< the item text (UTF-8 in the DSL)
};

/// One generated widget declaration (a DSL control line).
struct CtUi6Widget {
    std::string kind;         ///< label/lineedit/checkbox/button/toolbutton/radio/...
    std::string text;         ///< the display text (may be empty)
    std::string id;           ///< the id attribute (may be empty)
    bool checked = false;     ///< initial checked state (UI7 kinds)
    bool checkable = false;   ///< UI7: button/toolbutton checkable flag
    bool tristate = false;    ///< UI7: checkbox tri-state flag
    std::string group;        ///< UI7: radio group identifier (may be empty)
    /// UI8 W1-b: whitelisted `key=value` attributes in source order.
    /// An empty value means a word-only attribute (e.g. `textVisible`).
    std::vector<std::pair<std::string, std::string>> attrs;
    std::vector<CtUi6Item> items; ///< combobox: item list
};

/// One generated layout (a DSL `vbox`/`hbox` block).
struct CtUi6Layout {
    bool horizontal = false; ///< true = hbox, false = vbox
    /// The layout's children in SOURCE ORDER (widgets and nested
    /// sub-layouts interleaved; the generator preserves the ordering).
    struct Entry {
        CtUi6Widget widget;                  ///< a direct widget child
        std::unique_ptr<CtUi6Layout> layout; ///< a nested sub-layout
        bool isLayout = false;             ///< true for a nested sub-layout
    };
    std::vector<Entry> entries;
};

/// The parsed .ui description (one `window` per file).
struct CtUi6Window {
    std::string name; ///< the window name (-> Ct<Name>Ui struct name)
    CtUi6Layout root;   ///< the top-level layout
    /// The .ui source file name (basename; used in the generated header's
    /// "Source:" comment). Empty when the source has no file path.
    std::string source;
};

/// Parse a .ui DSL source into a CtUi6Window. Throws std::runtime_error on
/// syntax/semantic errors (unknown control, duplicate id, bad identifier,
/// invalid window name).
CtUi6Window parseUi(std::string_view source, std::string_view filePath);

/// Generate the C++ header text for `win`. Deterministic (U6-D8: the
/// output depends only on the parsed tree, not on process state).
std::string generateHeader(const CtUi6Window& win);

/// Full pipeline: parse + generate. Throws on error.
std::string buildHeader(std::string_view source, std::string_view filePath);

} // namespace crisp::ui6
