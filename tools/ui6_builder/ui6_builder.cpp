// ui6_builder.cpp - UI6 declarative-UI generator (tools/, crisp::ui6).
//
// A pure C++17 HOST executable: parses a line-based .ui DSL and emits a
// native C++ header (<Name>_ui_builder.h) that builds the described widget
// tree through the EXISTING crisp::ui public APIs (no moc, no qmake, no
// runtime DSL - U6-D1/D2). Three stages, each function <= 60 lines:
//   lexical    - tokenize the normalized source;
//   syntactic  - recursive-descent parser -> CtUi6Window;
//   generation - deterministic header text from the parsed tree (U6-D8).
//
// Input normalization (U6-D8): UTF-8 without BOM, LF line endings,
// `#`-comment stripping, trailing-whitespace trimming, blank-line
// collapsing - two runs over the same .ui file produce byte-identical
// output.
//
// Part of the CRISP project. Authoritative spec:
// docs/ui/10-ui6-architecture.md section 3.5 (DSL + generation rules).

#include "ui6_builder.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace crisp::ui6 {
namespace {

/// One lexical token (word / string / symbol / number).
struct CtUi6Token {
    enum class Kind : std::uint8_t {
        kWord,   ///< identifier-like run ([a-zA-Z_][a-zA-Z0-9_]*)
        kString, ///< quoted text literal ("..."; escapes resolved)
        kSymbol, ///< single punctuation char ({ } =)
        kEnd,    ///< end of the token stream
    };
    Kind kind = Kind::kEnd;
    std::string text; ///< the token text (unescaped for strings)
};

/// Strip a leading UTF-8 BOM (EF BB BF), if present.
std::string stripBom(const std::string& src) {
    constexpr unsigned char kUtf8Bom[] = {0xEF, 0xBB, 0xBF};
    if (src.size() >= 3 &&
        static_cast<unsigned char>(src[0]) == kUtf8Bom[0] &&
        static_cast<unsigned char>(src[1]) == kUtf8Bom[1] &&
        static_cast<unsigned char>(src[2]) == kUtf8Bom[2])
        return src.substr(3);
    return src;
}

/// Normalize the source (U6-D8): CRLF -> LF, strip `#` comments, trim
/// trailing whitespace, collapse blank lines. The result is the single
/// input of the lexical stage, so two runs over the same file produce the
/// same token stream (determinism).
std::string normalizeSource(std::string_view src) {
    const std::string bomless = stripBom(std::string(src));
    std::istringstream in(bomless);
    std::string line;
    std::string out;
    bool pendingBlank = false;
    while (std::getline(in, line)) {
        // CRLF -> LF: a trailing '\r' from the istringstream split.
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        // Strip a `#` comment - QUOTE-AWARE: a '#' inside a "..." literal
        // is text, not a comment (label "a#b" must keep its hash).
        bool inString = false;
        bool escaped = false;
        for (std::size_t k = 0; k < line.size(); ++k) {
            const char ch = line[k];
            if (escaped) {
                escaped = false;
                continue;
            }
            if (inString && ch == '\\') {
                escaped = true;
                continue;
            }
            if (ch == '"') {
                inString = !inString;
                continue;
            }
            if (!inString && ch == '#') {
                line.erase(k);
                break;
            }
        }
        // Trim trailing whitespace (space/tab).
        std::size_t end = line.size();
        while (end > 0 && (line[end - 1] == ' ' || line[end - 1] == '\t'))
            --end;
        line.erase(end);
        // Collapse consecutive blank lines into one.
        if (line.empty()) {
            if (!pendingBlank) {
                out += '\n';
                pendingBlank = true;
            }
            continue;
        }
        out += line;
        out += '\n';
        pendingBlank = false;
    }
    // Drop the single trailing newline left by the collapsing rule.
    while (!out.empty() && out.back() == '\n')
        out.pop_back();
    return out;
}

/// The lexical scanner: a state machine over the normalized source that
/// produces tokens. Fully table-less (a small switch); every path bounded.
class CtUi6Lexer {
public:
    explicit CtUi6Lexer(std::string_view src) : m_src(src) {}

    /// Read the next token (advances the position).
    CtUi6Token next() {
        skipWhitespace();
        if (m_pos >= m_src.size())
            return CtUi6Token{CtUi6Token::Kind::kEnd, {}};
        const char c = m_src[m_pos];
        if (c == '{' || c == '}' || c == '=') {
            ++m_pos;
            return CtUi6Token{CtUi6Token::Kind::kSymbol, std::string(1, c)};
        }
        if (c == '"')
            return lexString();
        if (isIdentStart(c))
            return lexWord();
        throw std::runtime_error(
            "ui6_builder: unexpected character '" + std::string(1, c) +
            "' at offset " + std::to_string(m_pos));
    }

    /// True if `c` starts an identifier.
    static bool isIdentStart(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
    }

    /// True if `c` continues an identifier.
    static bool isIdentChar(char c) {
        return isIdentStart(c) || (c >= '0' && c <= '9');
    }

    /// True when `id` would collide with a generated artefact or a C++
    /// keyword: the struct already has a `root` member, and a keyword would
    /// not compile. Rejecting here keeps "the generator validates its own
    /// product" (section 3.5) true for the emitted header.
    static bool isReservedId(const std::string& id) {
        static const char* const kReserved[] = {
            "root",   "ui",      "parent",  "alignas",  "alignof",
            "bool",   "break",   "case",    "catch",    "char",
            "class",  "const",   "continue","default",  "delete",
            "do",     "double",  "else",    "enum",     "explicit",
            "extern", "false",   "float",   "for",      "friend",
            "goto",   "if",      "inline",  "int",      "long",
            "namespace", "new",  "noexcept","nullptr",  "operator",
            "private","protected","public", "return",   "short",
            "signed", "sizeof",  "static",  "struct",   "switch",
            "template","this",   "throw",   "true",     "try",
            "typedef","typename","union",   "unsigned", "using",
            "virtual","void",    "volatile","while"};
        for (const char* r : kReserved) {
            if (id == r)
                return true;
        }
        return false;
    }

    /// True if `text` is a valid lowerCamelCase control identifier
    /// ([a-z_][a-zA-Z0-9_]* - the FIRST character must be lower case or
    /// an underscore; upper case is reserved for the window name, so it
    /// may only appear AFTER the first character, e.g. `nameLabel`).
    static bool isLowerId(const std::string& text) {
        if (text.empty())
            return false;
        const char first = text[0];
        if (!((first >= 'a' && first <= 'z') || first == '_'))
            return false;
        for (const char c : text) {
            if (!isIdentChar(c))
                return false;
        }
        return true;
    }

    /// The ONE-token pushback slot (the parser needs a single lookahead).
    /// Owned by the lexer, so no mutable file-scope state exists.
    void unread(CtUi6Token token) { m_unread = std::move(token); }

    /// The next token: a pushed-back token wins over a fresh read.
    CtUi6Token take() {
        if (m_unread.kind != CtUi6Token::Kind::kEnd) {
            CtUi6Token t = std::move(m_unread);
            m_unread = CtUi6Token{CtUi6Token::Kind::kEnd, {}};
            return t;
        }
        return next();
    }

    /// Drop any pushed-back token (parser reset).
    void resetPushback() {
        m_unread = CtUi6Token{CtUi6Token::Kind::kEnd, {}};
    }

private:
    /// Skip inter-token whitespace (space, tab, CR, LF).
    void skipWhitespace() {
        while (m_pos < m_src.size()) {
            const char c = m_src[m_pos];
            if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
                return;
            ++m_pos;
        }
    }

    /// Lex a word token ([a-zA-Z_][a-zA-Z0-9_]*).
    CtUi6Token lexWord() {
        const std::size_t start = m_pos;
        while (m_pos < m_src.size() && isIdentChar(m_src[m_pos]))
            ++m_pos;
        return CtUi6Token{CtUi6Token::Kind::kWord,
                     std::string(m_src.substr(start, m_pos - start))};
    }

    /// Lex a quoted string token ("..." with backslash escapes).
    CtUi6Token lexString() {
        ++m_pos; // consume the opening quote
        std::string text;
        while (m_pos < m_src.size()) {
            const char c = m_src[m_pos++];
            if (c == '"')
                return CtUi6Token{CtUi6Token::Kind::kString, std::move(text)};
            if (c == '\\' && m_pos < m_src.size()) {
                const char esc = m_src[m_pos++];
                switch (esc) {
                case 'n': text += '\n'; break;
                case 't': text += '\t'; break;
                case 'r': text += '\r'; break;
                case '"': text += '"'; break;
                case '\\': text += '\\'; break;
                default: text += esc; break;
                }
                continue;
            }
            text += c;
        }
        throw std::runtime_error("ui6_builder: unterminated string literal");
    }

    std::string_view m_src;
    std::size_t m_pos = 0;
    CtUi6Token m_unread{CtUi6Token::Kind::kEnd, {}};
};

/// Maximum layout nesting depth (bounded recursion, see parseLayoutBody).
inline constexpr int kMaxUi6LayoutDepth = 64;

/// Parse ONE control line (label/lineedit/checkbox/button/combobox
/// [text] [attrs] [ { item "..." ... } ]). The attribute list (id=... /
/// checked) and the text literal may appear in EITHER order (the spec
/// sample `checkbox "Enable" id=enabled checked`); the combobox item
/// block, when present, is the LAST element. The closing brace of the
/// enclosing layout is pushed back (it is not this control's token).
/// Parse the `id=<ident>` attribute (the caller consumed the `id` word).
void parseIdAttr(CtUi6Lexer& lex, CtUi6Widget& w) {
    CtUi6Token eq = lex.next();
    if (eq.kind != CtUi6Token::Kind::kSymbol || eq.text != "=")
        throw std::runtime_error("ui6_builder: expected '=' after 'id'");
    CtUi6Token idTok = lex.next();
    if (idTok.kind != CtUi6Token::Kind::kWord)
        throw std::runtime_error("ui6_builder: 'id' value must be an identifier");
    w.id = idTok.text;
}

/// Parse the combobox `{ item "..." ... }` block (the caller consumed '{').
void parseItemBlock(CtUi6Lexer& lex, CtUi6Widget& w) {
    for (;;) {
        CtUi6Token it = lex.next();
        if (it.kind == CtUi6Token::Kind::kSymbol && it.text == "}")
            return;
        if (it.kind == CtUi6Token::Kind::kWord && it.text == "item") {
            CtUi6Token s = lex.next();
            if (s.kind != CtUi6Token::Kind::kString)
                throw std::runtime_error(
                    "ui6_builder: 'item' requires a quoted text");
            CtUi6Item item;
            item.text = s.text;
            w.items.push_back(std::move(item));
            continue;
        }
        throw std::runtime_error(
            "ui6_builder: expected 'item \"...\"' or '}' in combobox block");
    }
}

/// Parse ONE control line (label/lineedit/checkbox/button/combobox
/// [text] [attrs] [ { item "..." ... } ]). The attribute list and the text
/// literal may appear in EITHER order; the combobox item block, when
/// present, is the LAST element. The enclosing layout's closing '}' is
/// pushed back (it is not this control's token).
CtUi6Layout::Entry parseControlLine(CtUi6Lexer& lex, const std::string& kind) {
    CtUi6Widget w;
    w.kind = kind;
    bool seenText = false;
    for (;;) {
        CtUi6Token t = lex.next();
        if (t.kind == CtUi6Token::Kind::kWord && t.text == "checked") {
            if (kind != "checkbox")
                throw std::runtime_error(
                    "ui6_builder: 'checked' is only valid on a checkbox");
            w.checked = true;
            continue;
        }
        if (t.kind == CtUi6Token::Kind::kWord && t.text == "id") {
            parseIdAttr(lex, w);
            continue;
        }
        if (t.kind == CtUi6Token::Kind::kString) {
            if (seenText)
                throw std::runtime_error(
                    "ui6_builder: a control accepts one text literal only");
            w.text = t.text;
            seenText = true;
            continue;
        }
        if (t.kind == CtUi6Token::Kind::kSymbol && t.text == "{") {
            if (kind != "combobox")
                throw std::runtime_error(
                    "ui6_builder: a '{' block is only valid on a combobox");
            parseItemBlock(lex, w);
            continue;
        }
        if (t.kind == CtUi6Token::Kind::kSymbol && t.text == "}") {
            lex.unread(std::move(t)); // the enclosing layout's closing brace
            break;
        }
        if (t.kind == CtUi6Token::Kind::kEnd)
            break; // end of input: the enclosing layout reports the error
        if (t.kind == CtUi6Token::Kind::kWord) {
            // The DSL is line-based: a word that is not an attribute keyword
            // starts the NEXT entry (control or layout). Push it back.
            lex.unread(std::move(t));
            break;
        }
        throw std::runtime_error(
            "ui6_builder: unexpected token after '" + kind + "'");
    }

    CtUi6Layout::Entry entry;
    entry.widget = std::move(w);
    entry.isLayout = false;
    return entry;
}

/// Parse ONE layout block: `vbox { ... }` / `hbox { ... }` (the caller
/// consumed the layout keyword; this function consumes the '{' and the
/// entries up to the matching '}'). Forward declaration: the layout body
/// recurses into nested blocks (mutual recursion).
std::unique_ptr<CtUi6Layout> parseLayoutBlock(CtUi6Lexer& lex, bool horizontal,
                                            int depth,
                                            std::set<std::string>& ids);

/// Parse the CONTENT of one layout block (vbox/hbox { ... }): the entries
/// between the braces. Returns when the closing '}' is read. Nested
/// layout blocks (a nested `vbox {`/`hbox {` keyword) are parsed by
/// parseLayoutBlock.
std::unique_ptr<CtUi6Layout> parseLayoutBody(CtUi6Lexer& lex, bool horizontal,
                                           int depth, std::set<std::string>& ids) {
    // Bounded recursion (design: "bounded and testable"): a pathologically
    // nested .ui must fail cleanly instead of overflowing the stack.
    if (depth > kMaxUi6LayoutDepth)
        throw std::runtime_error(
            "ui6_builder: layout nesting exceeds the maximum depth");
    auto layout = std::make_unique<CtUi6Layout>();
    layout->horizontal = horizontal;
    for (;;) {
        CtUi6Token t = lex.take();
        if (t.kind == CtUi6Token::Kind::kEnd)
            throw std::runtime_error(
                "ui6_builder: unterminated layout block (missing '}')");
        if (t.kind == CtUi6Token::Kind::kSymbol && t.text == "}")
            return layout; // the enclosing block closes
        if (t.kind != CtUi6Token::Kind::kWord)
            throw std::runtime_error(
                "ui6_builder: expected a control or layout keyword");
        if (t.text == "vbox" || t.text == "hbox") {
            // A nested layout: the block opens on the same line.
            const bool nestedHorizontal = (t.text == "hbox");
            layout->entries.push_back(
                CtUi6Layout::Entry{/*widget*/ {},
                                 parseLayoutBlock(lex, nestedHorizontal,
                                                  depth + 1, ids),
                                 /*isLayout*/ true});
            continue;
        }
        if (t.text == "label" || t.text == "lineedit" || t.text == "checkbox" ||
            t.text == "button" || t.text == "combobox") {
            CtUi6Layout::Entry e = parseControlLine(lex, t.text);
            if (!e.widget.id.empty()) {
                // Naming rule (section 3.5): an id is a lowerCamelCase identifier
                // ([a-z_][a-z0-9_]*); upper case is reserved for the
                // window name. Rejected at GENERATION time (the generator
                // validates its own product, section 3.5 contract).
                if (!CtUi6Lexer::isLowerId(e.widget.id))
                    throw std::runtime_error(
                        "ui6_builder: id '" + e.widget.id +
                        "' must be a lowerCamelCase identifier "
                        "([a-z_][a-zA-Z0-9_]*)");
                if (CtUi6Lexer::isReservedId(e.widget.id))
                    throw std::runtime_error(
                        "ui6_builder: id '" + e.widget.id +
                        "' is reserved (it would collide with a generated "
                        "member or a C++ keyword)");
                if (ids.count(e.widget.id) != 0)
                    throw std::runtime_error(
                        "ui6_builder: duplicate id '" + e.widget.id + "'");
                ids.insert(e.widget.id);
            }
            layout->entries.push_back(std::move(e));
            continue;
        }
        throw std::runtime_error(
            "ui6_builder: unknown control '" + t.text + "'");
    }
}

/// Parse ONE layout block: `vbox { ... }` / `hbox { ... }` (definition;
/// see the forward declaration above).
std::unique_ptr<CtUi6Layout> parseLayoutBlock(CtUi6Lexer& lex, bool horizontal,
                                            int depth,
                                            std::set<std::string>& ids) {
    CtUi6Token open = lex.take();
    if (open.kind != CtUi6Token::Kind::kSymbol || open.text != "{")
        throw std::runtime_error(
            "ui6_builder: expected '{' after the layout keyword");
    return parseLayoutBody(lex, horizontal, depth, ids);
}

/// Parse the whole window: `window "Name" { vbox { ... } }`.
CtUi6Window parseWindow(CtUi6Lexer& lex, std::string_view filePath) {
    CtUi6Token w = lex.take();
    if (w.kind != CtUi6Token::Kind::kWord || w.text != "window")
        throw std::runtime_error(
            "ui6_builder: the file must start with 'window'");
    CtUi6Token nameTok = lex.take();
    if (nameTok.kind != CtUi6Token::Kind::kString)
        throw std::runtime_error(
            "ui6_builder: 'window' requires a quoted name");
    const std::string name = nameTok.text;
    if (name.empty() || !CtUi6Lexer::isIdentStart(name[0]) ||
        !std::all_of(name.begin(), name.end(), [](char c) {
            return CtUi6Lexer::isIdentStart(c) || (c >= '0' && c <= '9');
        }))
        throw std::runtime_error(
            "ui6_builder: invalid window name '" + name +
            "' (identifiers only; letters may be upper case)");
    CtUi6Token open = lex.take();
    if (open.kind != CtUi6Token::Kind::kSymbol || open.text != "{")
        throw std::runtime_error(
            "ui6_builder: expected '{' after the window name");
    CtUi6Token rootTok = lex.take();
    if (rootTok.kind != CtUi6Token::Kind::kWord ||
        (rootTok.text != "vbox" && rootTok.text != "hbox"))
        throw std::runtime_error(
            "ui6_builder: the window body must start with a 'vbox' or "
            "'hbox' layout");

    CtUi6Window win;
    win.name = name;
    win.source = filePath.empty()
                     ? std::string{}
                     : std::string{filePath.substr(filePath.find_last_of('/') +
                                                   1)};
    std::set<std::string> ids;
    win.root =
        std::move(*parseLayoutBlock(lex, rootTok.text == "hbox", 1, ids));

    // The window block's own closing '}' (parseLayoutBlock consumed the
    // root layout's '}' only).
    const CtUi6Token close = lex.take();
    if (close.kind != CtUi6Token::Kind::kSymbol || close.text != "}")
        throw std::runtime_error(
            "ui6_builder: expected '}' closing the window block");

    // The whole file must be consumed (a trailing control AFTER the window
    // block is a syntax error, not a silently-ignored fragment).
    const CtUi6Token end = lex.take();
    if (end.kind != CtUi6Token::Kind::kEnd)
        throw std::runtime_error(
            "ui6_builder: unexpected content after the window block");
    return win;
}

} // namespace (anonymous)

CtUi6Window parseUi(std::string_view source, std::string_view filePath) {
    const std::string normalized = normalizeSource(source);
    CtUi6Lexer lex(normalized);
    lex.resetPushback();
    return parseWindow(lex, filePath);
}

namespace {

/// The C++ class name SUFFIX for a widget KIND (the concrete control
/// class is "Ct" + the returned suffix, e.g. "label" -> "CtLabel").
std::string kindType(const std::string& kind) {
    if (kind == "label")
        return "Label";
    if (kind == "lineedit")
        return "LineEdit";
    if (kind == "checkbox")
        return "CheckBox";
    if (kind == "button")
        return "PushButton";
    if (kind == "combobox")
        return "ComboBox";
    return "WidgetBase"; // unreachable (the parser validates kinds)
}

/// Decode one UTF-8 code point starting at `i` (advanced past the encoded
/// sequence). Throws on malformed input: silently emitting the raw bytes
/// would corrupt the generated u16 literal.
std::uint32_t decodeUtf8(const std::string& text, std::size_t& i) {
    const auto byte = [&](std::size_t k) {
        return static_cast<unsigned char>(text[k]);
    };
    const unsigned char b0 = byte(i);
    std::uint32_t cp = 0;
    std::size_t extra = 0;
    if (b0 < 0x80) {
        cp = b0;
        extra = 0;
    } else if ((b0 & 0xE0) == 0xC0) {
        cp = b0 & 0x1Fu;
        extra = 1;
    } else if ((b0 & 0xF0) == 0xE0) {
        cp = b0 & 0x0Fu;
        extra = 2;
    } else if ((b0 & 0xF8) == 0xF0) {
        cp = b0 & 0x07u;
        extra = 3;
    } else {
        throw std::runtime_error("ui6_builder: invalid UTF-8 lead byte");
    }
    if (i + extra >= text.size())
        throw std::runtime_error("ui6_builder: truncated UTF-8 sequence");
    for (std::size_t k = 1; k <= extra; ++k) {
        const unsigned char bk = byte(i + k);
        if ((bk & 0xC0) != 0x80)
            throw std::runtime_error("ui6_builder: invalid UTF-8 cont. byte");
        cp = (cp << 6) | (bk & 0x3Fu);
    }
    i += extra + 1;
    return cp;
}

/// Escape `text` as a u16 string literal body: ASCII printable chars are
/// verbatim, everything else becomes \uXXXX (surrogate pairs above the BMP).
/// The DSL input is UTF-8, so the code points are decoded FIRST - emitting
/// the raw bytes one by one as \u00XX would silently corrupt any non-ASCII
/// text.
std::string u16Literal(const std::string& text) {
    std::string out = "u\"";
    for (std::size_t i = 0; i < text.size();) {
        const std::uint32_t cp = decodeUtf8(text, i);
        if (cp == '"') {
            out += "\\\"";
        } else if (cp == '\\') {
            out += "\\\\";
        } else if (cp >= 0x20 && cp < 0x7F) {
            out += static_cast<char>(cp);
        } else if (cp <= 0xFFFF) {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "\\u%04X",
                          static_cast<unsigned>(cp));
            out += buf;
        } else {
            const std::uint32_t v = cp - 0x10000u;
            const std::uint32_t hi = 0xD800u + (v >> 10);
            const std::uint32_t lo = 0xDC00u + (v & 0x3FFu);
            char buf[24];
            std::snprintf(buf, sizeof(buf), "\\u%04X\\u%04X",
                          static_cast<unsigned>(hi), static_cast<unsigned>(lo));
            out += buf;
        }
    }
    out += "\"";
    return out;
}

/// The field NAME of an id'd widget (member of the Ct<Name>Ui struct).
std::string fieldName(const CtUi6Widget& w) {
    return w.id; // ids are already lowerCamelCase identifiers
}

/// The C++ header/struct/factory names derived from the window name.
struct CtUi6Names {
    std::string header;  ///< <Name>_ui_builder.h
    std::string structName; ///< Ct<Name>Ui
    std::string buildFn;  ///< build<Name>Ui
};

CtUi6Names windowNames(const CtUi6Window& win) {
    CtUi6Names n;
    n.header = win.name + "_ui_builder.h";
    n.structName = "Ct" + win.name + "Ui";
    n.buildFn = "build" + win.name + "Ui";
    return n;
}

/// Collect the id'd widgets in SOURCE order (depth-first walk of the
/// layout tree) - the struct members + the static_assert list.
std::vector<const CtUi6Widget*> idWidgets(const CtUi6Window& win) {
    std::vector<const CtUi6Widget*> out;
    const auto walk = [&](const auto& self, const CtUi6Layout& layout) -> void {
        for (const auto& e : layout.entries) {
            if (e.isLayout) {
                self(self, *e.layout);
                continue;
            }
            if (!e.widget.id.empty())
                out.push_back(&e.widget);
        }
    };
    walk(walk, win.root);
    return out;
}

} // namespace (anonymous)

namespace {

/// Emit one widget-creation statement block for every entry of `layout`
/// (recursively for nested layouts). `layoutVar` is the C++ local holding
/// the current CtBoxLayout; layout locals are numbered (l1, l2, ...) and
/// widget locals (w0, w1, ...) so siblings never collide in one scope.
struct CtUi6Emitter {
    std::ostringstream& out;
    std::size_t layoutCounter = 0;
    std::size_t widgetCounter = 0;

    void emitWidget(const CtUi6Widget& w, const std::string& ind,
                    const std::string& layoutVar) {
        const std::string var = "w" + std::to_string(widgetCounter++);
        const std::string text =
            w.text.empty() ? "" : ", " + u16Literal(w.text);
        out << ind << "auto " << var << " = Ct" << kindType(w.kind)
            << "::create(ui.root" << text << ");\n";
        if (!w.id.empty())
            out << ind << "ui." << fieldName(w) << " = " << var << ";\n";
        if (w.checked)
            out << ind << var << "->setChecked(true);\n";
        for (const auto& item : w.items)
            out << ind << var << "->addItem(" << u16Literal(item.text)
                << ");\n";
        out << ind << layoutVar << "->addWidget(" << var << ");\n";
    }

    void emitTree(const CtUi6Layout& layout, const std::string& layoutVar,
                  int depth) {
        const std::string ind(static_cast<std::size_t>(depth) * 4, ' ');
        for (const auto& e : layout.entries) {
            if (!e.isLayout) {
                emitWidget(e.widget, ind, layoutVar);
                continue;
            }
            const std::string sub = "l" + std::to_string(++layoutCounter);
            out << ind << "auto " << sub
                << " = std::make_unique<CtBoxLayout>(\n";
            out << ind << "    CtBoxLayout::Direction::k"
                << (e.layout->horizontal ? "Horizontal" : "Vertical") << ");\n";
            emitTree(*e.layout, sub, depth + 1);
            out << ind << layoutVar << "->addLayout(std::move(" << sub
                << "));\n";
        }
    }
};

/// Emit the file header: the pragma, the generated-by comment and the
/// includes.
void emitPrologue(std::ostringstream& out, const CtUi6Window& win) {
    out << "#pragma once\n";
    out << "// Generated by ui6_builder -- DO NOT EDIT. Source: "
        << (win.source.empty() ? win.name + ".ui" : win.source) << "\n";
    out << "\n";
    out << "#include \"ui/ct_widget_base.h\"\n";
    out << "#include \"ui/ct_box_layout.h\"\n";
    out << "#include \"ui/ct_label.h\"\n";
    out << "#include \"ui/ct_line_edit.h\"\n";
    out << "#include \"ui/ct_push_button.h\"\n";
    out << "#include \"ui/ct_check_box.h\"\n";
    out << "#include \"ui/ct_combo_box.h\"\n";
    out << "\n";
}

/// Emit the result struct: the root plus one strong reference per id.
void emitStruct(std::ostringstream& out, const CtUi6Window& win,
                const CtUi6Names& n,
                const std::vector<const CtUi6Widget*>& ids) {
    out << "namespace crisp::ui {\n";
    out << "\n";
    out << "/// Build the widget tree described by " << win.name
        << ".ui. `parent` is the owner; returns a struct with one strong\n";
    out << "/// reference per `id` widget.\n";
    out << "struct " << n.structName << " {\n";
    out << "    std::shared_ptr<CtWidgetBase> root;\n";
    for (const CtUi6Widget* w : ids)
        out << "    std::shared_ptr<Ct" << kindType(w->kind) << "> "
            << fieldName(*w) << ";\n";
    out << "};\n";
    out << "\n";
}

/// Emit the inline builder function (prologue + the emitted tree + the
/// epilogue).
void emitBuildFunction(std::ostringstream& out, const CtUi6Window& win,
                       const CtUi6Names& n) {
    out << "inline " << n.structName << " " << n.buildFn << "(\n";
    out << "    const std::shared_ptr<CtWidgetBase>& parent) {\n";
    out << "    " << n.structName << " ui;\n";
    out << "    ui.root = CtWidgetBase::create(parent);\n";
    out << "    auto rootLayout = std::make_unique<CtBoxLayout>(\n";
    out << "        CtBoxLayout::Direction::k"
        << (win.root.horizontal ? "Horizontal" : "Vertical") << ");\n";
    CtUi6Emitter emitter{out};
    emitter.emitTree(win.root, "rootLayout", 1);
    out << "    return ui;\n";
    out << "}\n";
    out << "\n";
    out << "} // namespace crisp::ui\n";
}

} // namespace (anonymous)

std::string generateHeader(const CtUi6Window& win) {
    // Stage 3 - code generation. Deterministic (U6-D8): the output is a
    // pure function of the parsed tree, and the formatting is fixed
    // (LF line endings, UTF-8 without BOM).
    const CtUi6Names n = windowNames(win);
    const std::vector<const CtUi6Widget*> ids = idWidgets(win);
    std::ostringstream out;
    emitPrologue(out, win);
    emitStruct(out, win, n, ids);
    emitBuildFunction(out, win, n);
    return out.str();
}

std::string buildHeader(std::string_view source, std::string_view filePath) {
    return generateHeader(parseUi(source, filePath));
}

} // namespace crisp::ui6

namespace {

#ifndef UI6_BUILDER_NO_MAIN
/// Read a whole file into a string. The FILE* is owned by a unique_ptr with
/// a fclose deleter (RAII): a throw from content.append() must not leak the
/// handle. Read errors are reported as a throw (the CLI turns it into a
/// non-zero exit, section 3.5 contract).
std::string readFile(const char* path) {
    const std::unique_ptr<std::FILE, int (*)(std::FILE*)> file(
        std::fopen(path, "rb"), &std::fclose);
    if (!file)
        throw std::runtime_error(std::string("ui6_builder: cannot open '") +
                                 path + "'");
    std::string content;
    char buf[4096];
    std::size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof(buf), file.get())) > 0)
        content.append(buf, n);
    if (std::ferror(file.get()))
        throw std::runtime_error(std::string("ui6_builder: read failed for '") +
                                 path + "'");
    return content;
}

/// Write a whole file. Same RAII discipline as readFile: the handle is owned
/// by a unique_ptr, and any short write / flush failure throws so the CMake
/// generation rule sees a non-zero exit.
void writeFile(const std::string& path, const std::string& content) {
    const std::unique_ptr<std::FILE, int (*)(std::FILE*)> file(
        std::fopen(path.c_str(), "wb"), &std::fclose);
    if (!file)
        throw std::runtime_error(std::string("ui6_builder: cannot write '") +
                                 path + "'");
    const std::size_t written =
        std::fwrite(content.data(), 1, content.size(), file.get());
    const bool ok = written == content.size() &&
                    std::fflush(file.get()) == 0 &&
                    std::ferror(file.get()) == 0;
    if (!ok)
        throw std::runtime_error(std::string("ui6_builder: write failed for '") +
                                 path + "'");
}
#endif // UI6_BUILDER_NO_MAIN

} // namespace

/// The host-generator entry point (U6-D1): reads a .ui file, generates the
/// <Name>_ui_builder.h header and writes it into the OUTPUT DIRECTORY (the
/// second argument; the CMake generation rule points it at the build tree).
/// Any parse/generation error prints a message to stderr and exits
/// non-zero (the build stops - the generator validates its own product,
/// section 3.5 contract).
/// NOTE: guarded by UI6_BUILDER_NO_MAIN so the unit-test target can compile
/// this TU into itself and bring its own main() (the test harness).
#ifndef UI6_BUILDER_NO_MAIN
/// True when `path` looks like a header file (ends with ".h").
bool hasHeaderSuffix(const std::string& path) {
    return path.size() > 2 && path.compare(path.size() - 2, 2, ".h") == 0;
}

/// The file-name stem of `path` (text after the last separator, minus the
/// extension).
std::string fileStem(const std::string& path) {
    const std::size_t sep = path.find_last_of("/\\");
    const std::string name =
        sep == std::string::npos ? path : path.substr(sep + 1);
    const std::size_t dot = name.find_last_of('.');
    return dot == std::string::npos ? name : name.substr(0, dot);
}

/// The host-generator entry point (U6-D1): reads a .ui file and writes the
/// generated header. The second argument is EITHER a directory (the output
/// name derives from the window name) OR a full .h path - the build rule
/// passes the exact path, so the CMake OUTPUT can never diverge from the
/// produced file. Any parse/generation error prints a message to stderr and
/// exits non-zero (the generator validates its own product, section 3.5).
int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr,
                     "usage: ui6_builder <file.ui> <output-dir|output.h>\n"
                     "  reads a line-based .ui DSL and writes the generated\n"
                     "  C++ builder header (<Name>_ui_builder.h)\n");
        return 2;
    }
    try {
        const std::string source = readFile(argv[1]);
        const crisp::ui6::CtUi6Window win = crisp::ui6::parseUi(source, argv[1]);
        const std::string header = crisp::ui6::generateHeader(win);
        const std::string outArg = argv[2];
        std::string outPath;
        if (hasHeaderSuffix(outArg)) {
            // An explicit path: verify the stem matches the window name,
            // otherwise the CMake OUTPUT would silently differ from the
            // produced header.
            if (fileStem(outArg) != win.name + "_ui_builder") {
                std::fprintf(stderr,
                             "ui6_builder: output '%s' does not match the "
                             "window name '%s' (expected '%s_ui_builder.h')\n",
                             outArg.c_str(), win.name.c_str(),
                             win.name.c_str());
                return 1;
            }
            outPath = outArg;
        } else {
            outPath = outArg + "/" + win.name + "_ui_builder.h";
        }
        writeFile(outPath, header);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "ui6_builder: %s\n", e.what());
        return 1;
    }
}
#endif // UI6_BUILDER_NO_MAIN
