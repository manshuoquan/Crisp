// ui6_builder.cpp - UI6 declarative-UI generator (tools/, crisp::ui6).
//
// A pure C++17 OFFLINE HOST executable: a developer runs it manually; it
// parses a line-based .ui DSL and emits a native C++ header that is audited
// and committed as ordinary source. CMake never generates C++ at build time
// (AGENTS principle 6, U6-D1/D16). The emitted code builds the widget tree
// through the EXISTING crisp::ui public APIs (no moc, no qmake, no runtime
// DSL). Three stages, each function <= 60 lines:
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
#include <climits>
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
        kNumber, ///< UI8 W1-b: signed decimal integer attribute value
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
        if ((c >= '0' && c <= '9') ||
            (c == '-' && m_pos + 1 < m_src.size() &&
             m_src[m_pos + 1] >= '0' && m_src[m_pos + 1] <= '9'))
            return lexNumber();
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

    /// Lex a signed decimal integer (UI8 W1-b attribute values).
    CtUi6Token lexNumber() {
        const std::size_t start = m_pos;
        if (m_src[m_pos] == '-')
            ++m_pos;
        while (m_pos < m_src.size() && m_src[m_pos] >= '0' &&
               m_src[m_pos] <= '9')
            ++m_pos;
        if (m_pos < m_src.size() && isIdentStart(m_src[m_pos]))
            throw std::runtime_error(
                "ui6_builder: integer attribute value has a trailing word");
        return CtUi6Token{CtUi6Token::Kind::kNumber,
                          std::string(m_src.substr(start, m_pos - start))};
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

/// True when `checked` is a legal initial attribute for the kind (UI7 D7).
bool allowsChecked(const std::string& kind) {
    return kind == "checkbox" || kind == "button" || kind == "toolbutton" ||
           kind == "radio" || kind == "groupbox";
}

/// True when `checkable` is a legal attribute for the kind (UI7 D7).
bool allowsCheckable(const std::string& kind) {
    return kind == "button" || kind == "toolbutton" || kind == "groupbox";
}

/// True for a DSL kind whose C++ class exists (UI8 W1-b extends the UI7
/// list). `kindType()` also maps later-wave kinds, but the parser must not
/// emit a header referring to classes that are not implemented yet.
bool isKnownKind(const std::string& kind) {
    return kind == "label" || kind == "lineedit" || kind == "checkbox" ||
           kind == "button" || kind == "combobox" || kind == "toolbutton" ||
           kind == "radio" || kind == "scrollbar" || kind == "frame" ||
           kind == "groupbox" || kind == "slider" || kind == "progressbar";
}

/// True when a plain `"text"` literal is a valid control argument.
bool allowsText(const std::string& kind) {
    return kind == "label" || kind == "lineedit" || kind == "checkbox" ||
           kind == "button" || kind == "combobox" || kind == "toolbutton" ||
           kind == "radio" || kind == "groupbox";
}

/// The expected value type of a UI8 W1-b `key=value` attribute.
enum class CtAttrKind : std::uint8_t { kNone, kInt, kText, kWord };

/// Whitelist `key=value` attributes per kind (docs/ui/20 rev.3 sec. 5.1).
CtAttrKind attrKind(const std::string& kind, const std::string& key) {
    if (key == "lineWidth")
        return kind == "frame" ? CtAttrKind::kInt : CtAttrKind::kNone;
    if (key == "singleStep" || key == "pageStep")
        return kind == "slider" ? CtAttrKind::kInt : CtAttrKind::kNone;
    if (key == "value" || key == "min" || key == "max") {
        if (kind == "slider" || kind == "progressbar" ||
            kind == "scrollbar")
            return CtAttrKind::kInt;
        return CtAttrKind::kNone;
    }
    if (key == "title")
        return kind == "groupbox" ? CtAttrKind::kText : CtAttrKind::kNone;
    if (key == "shape")
        return kind == "frame" ? CtAttrKind::kWord : CtAttrKind::kNone;
    if (key == "orientation")
        return kind == "slider" || kind == "scrollbar"
                   ? CtAttrKind::kWord
                   : CtAttrKind::kNone;
    if (key == "textVisible")
        return kind == "progressbar" ? CtAttrKind::kWord
                                     : CtAttrKind::kNone;
    return CtAttrKind::kNone;
}

/// Validate a word-valued attribute against its closed enum (fail-closed).
bool isAttrWordValid(const std::string& key, const std::string& value) {
    if (key == "shape")
        return value == "noframe" || value == "box" || value == "panel" ||
               value == "hline" || value == "vline";
    if (key == "orientation")
        return value == "horizontal" || value == "vertical";
    if (key == "textVisible")
        return value == "true" || value == "false";
    return false;
}

/// True when `text` is a decimal integer that fits in `int` (32-bit).
bool isInt32Literal(const std::string& text) {
    if (text.empty())
        return false;
    const bool negative = text.front() == '-';
    const std::string digits = negative ? text.substr(1) : text;
    const std::string limit = negative ? "2147483648" : "2147483647";
    if (digits.empty() || digits.size() > limit.size())
        return false;
    // Leading zeros would become an octal C++ literal (e.g. 075 -> 61).
    if (digits.size() > 1 && digits.front() == '0')
        return false;
    if (digits.size() == limit.size() && digits > limit)
        return false;
    for (const char c : digits) {
        if (c < '0' || c > '9')
            return false;
    }
    return true;
}

/// Parse one whitelisted `key=value` attribute into `w.attrs`.
bool parseW1bAttr(CtUi6Lexer& lex, CtUi6Widget& w, const std::string& key) {
    const CtAttrKind expected = attrKind(w.kind, key);
    if (expected == CtAttrKind::kNone)
        return false;
    const CtUi6Token eq = lex.next();
    if (eq.kind != CtUi6Token::Kind::kSymbol || eq.text != "=")
        throw std::runtime_error("ui6_builder: expected '=' after '" + key + "'");
    const CtUi6Token value = lex.next();
    if (expected == CtAttrKind::kInt &&
        (value.kind != CtUi6Token::Kind::kNumber ||
         !isInt32Literal(value.text)))
        throw std::runtime_error(
            "ui6_builder: '" + key + "' requires an int-ranged integer");
    if (expected == CtAttrKind::kText && value.kind != CtUi6Token::Kind::kString)
        throw std::runtime_error("ui6_builder: '" + key + "' requires a string");
    if (expected == CtAttrKind::kWord &&
        (value.kind != CtUi6Token::Kind::kWord ||
         !isAttrWordValid(key, value.text)))
        throw std::runtime_error("ui6_builder: invalid '" + key + "' value");
    for (const auto& a : w.attrs) {
        if (a.first == key)
            throw std::runtime_error("ui6_builder: duplicate attribute '" + key + "'");
    }
    w.attrs.emplace_back(key, value.text);
    return true;
}

/// Parse `group=<ident>` for a radio (UI7 D7). The identifier follows the
/// same lowerCamel/reserved-word rules as widget ids.
void parseGroupAttr(CtUi6Lexer& lex, CtUi6Widget& w) {
    const CtUi6Token eq = lex.next();
    if (eq.kind != CtUi6Token::Kind::kSymbol || eq.text != "=")
        throw std::runtime_error("ui6_builder: expected '=' after 'group'");
    const CtUi6Token group = lex.next();
    if (group.kind != CtUi6Token::Kind::kWord ||
        !CtUi6Lexer::isLowerId(group.text) ||
        CtUi6Lexer::isReservedId(group.text))
        throw std::runtime_error(
            "ui6_builder: 'group' requires a lowerCamelCase identifier");
    w.group = group.text;
}

/// Parse one recognized control attribute; returns false when `t` starts a
/// new entry instead. Keeps parseControlLine within the 60-line limit.
bool parseControlAttr(CtUi6Lexer& lex, CtUi6Widget& w,
                      const CtUi6Token& t) {
    if (t.kind != CtUi6Token::Kind::kWord)
        return false;
    if (t.text == "checked") {
        if (!allowsChecked(w.kind))
            throw std::runtime_error(
                "ui6_builder: 'checked' is not valid on this control");
        w.checked = true;
        if (allowsCheckable(w.kind))
            w.checkable = true; // checked implies checkable on button/toolbutton
        return true;
    }
    if (t.text == "checkable") {
        if (!allowsCheckable(w.kind))
            throw std::runtime_error(
                "ui6_builder: 'checkable' is only valid on button/toolbutton");
        w.checkable = true;
        return true;
    }
    if (t.text == "tristate") {
        if (w.kind != "checkbox")
            throw std::runtime_error(
                "ui6_builder: 'tristate' is only valid on a checkbox");
        w.tristate = true;
        return true;
    }
    if (t.text == "group") {
        if (w.kind != "radio")
            throw std::runtime_error(
                "ui6_builder: 'group' is only valid on a radio");
        parseGroupAttr(lex, w);
        return true;
    }
    if (parseW1bAttr(lex, w, t.text))
        return true;
    if (t.text == "id") {
        parseIdAttr(lex, w);
        return true;
    }
    return false;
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
        if (parseControlAttr(lex, w, t))
            continue;
        if (t.kind == CtUi6Token::Kind::kString) {
            if (!allowsText(kind))
                throw std::runtime_error(
                    "ui6_builder: a text literal is not valid on this control");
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
        if (isKnownKind(t.text)) {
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
    const std::size_t slash = filePath.find_last_of("/\\");
    win.source = slash == std::string_view::npos
                     ? std::string{filePath}
                     : std::string{filePath.substr(slash + 1)};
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
    if (kind == "toolbutton")
        return "ToolButton";
    if (kind == "radio")
        return "RadioButton";
    // UI8 W1-b implemented kinds.
    if (kind == "scrollbar")
        return "ScrollBar";
    if (kind == "frame")
        return "Frame";
    if (kind == "groupbox")
        return "GroupBox";
    if (kind == "slider")
        return "Slider";
    if (kind == "progressbar")
        return "ProgressBar";
    // UI8 W1-c..W1-e mappings (declared by docs/ui/20 rev.3 sec. 5.1;
    // isKnownKind() keeps them out of the parser until their class lands).
    if (kind == "abstractslider")
        return "AbstractSlider";
    if (kind == "abstractspinbox")
        return "AbstractSpinBox";
    if (kind == "spinbox")
        return "SpinBox";
    if (kind == "doublespinbox")
        return "DoubleSpinBox";
    if (kind == "dial")
        return "Dial";
    if (kind == "lcdnumber")
        return "LcdNumber";
    if (kind == "rubberband")
        return "RubberBand";
    if (kind == "sizegrip")
        return "SizeGrip";
    if (kind == "focusframe")
        return "FocusFrame";
    if (kind == "datetimeedit")
        return "DateTimeEdit";
    if (kind == "dateedit")
        return "DateEdit";
    if (kind == "timeedit")
        return "TimeEdit";
    if (kind == "keysequenceedit")
        return "KeySequenceEdit";
    if (kind == "commandlinkbutton")
        return "CommandLinkButton";
    return "WidgetBase"; // unreachable (the parser validates kinds)
}

/// Decode one UTF-8 code point starting at `i` (advanced past the encoded
/// sequence). Overlong forms, surrogates and out-of-range code points are
/// rejected: emitting them as C++ UCN would produce an ill-formed header.
std::uint32_t decodeUtf8(const std::string& text, std::size_t& i) {
    const auto byte = [&](std::size_t k) {
        return static_cast<unsigned char>(text[k]);
    };
    const unsigned char b0 = byte(i);
    std::uint32_t cp = 0;
    std::size_t extra = 0;
    if (b0 < 0x80) {
        cp = b0;
    } else if (b0 >= 0xC2 && b0 <= 0xDF) {
        cp = b0 & 0x1Fu;
        extra = 1;
    } else if (b0 >= 0xE0 && b0 <= 0xEF) {
        cp = b0 & 0x0Fu;
        extra = 2;
    } else if (b0 >= 0xF0 && b0 <= 0xF4) {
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
    if ((extra == 2 && cp < 0x800u) || (extra == 3 && cp < 0x10000u))
        throw std::runtime_error("ui6_builder: overlong UTF-8 sequence");
    if (cp >= 0xD800u && cp <= 0xDFFFu)
        throw std::runtime_error("ui6_builder: UTF-8 surrogate code point");
    if (cp > 0x10FFFFu)
        throw std::runtime_error("ui6_builder: UTF-8 code point out of range");
    i += extra + 1;
    return cp;
}

/// Escape `text` as a valid u16 string literal body. ASCII printables and
/// named control escapes stay verbatim; other BMP scalars use \uXXXX.
/// C++17 forbids UCNs for controls/surrogates, so those inputs are rejected
/// instead of emitting an uncompilable generated header.
std::string u16Literal(const std::string& text) {
    std::string out = "u\"";
    for (std::size_t i = 0; i < text.size();) {
        const std::uint32_t cp = decodeUtf8(text, i);
        if (cp == '"') {
            out += "\\\"";
        } else if (cp == '\\') {
            out += "\\\\";
        } else if (cp == '\n') {
            out += "\\n";
        } else if (cp == '\t') {
            out += "\\t";
        } else if (cp == '\r') {
            out += "\\r";
        } else if (cp == '\b') {
            out += "\\b";
        } else if (cp == '\f') {
            out += "\\f";
        } else if (cp == '\v') {
            out += "\\v";
        } else if (cp < 0x20 || (cp >= 0x7F && cp < 0xA0)) {
            throw std::runtime_error(
                "ui6_builder: unsupported control character in text");
        } else if (cp > 0xFFFF) {
            throw std::runtime_error(
                "ui6_builder: non-BMP text is not supported in generated C++");
        } else if (cp < 0x7F) {
            out += static_cast<char>(cp);
        } else {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "\\u%04X",
                          static_cast<unsigned>(cp));
            out += buf;
        }
    }
    out += "\"";
    return out;
}

/// Map a validated `shape` word to its C++ enum suffix.
std::string shapeSuffix(const std::string& shape) {
    if (shape == "noframe") return "NoFrame";
    if (shape == "panel") return "Panel";
    if (shape == "hline") return "HLine";
    if (shape == "vline") return "VLine";
    return "Box";
}

/// First `key=value` attribute value (empty when the key is absent).
std::string attrValue(const CtUi6Widget& w, const std::string& key) {
    for (const auto& a : w.attrs) {
        if (a.first == key)
            return a.second;
    }
    return {};
}

/// UI8 W1-b: extra `create()` arguments for the geometry-less controls.
std::string w1bCreateArgs(const CtUi6Widget& w) {
    if (w.kind == "groupbox") {
        const std::string title = w.text.empty() ? attrValue(w, "title") : w.text;
        return ", " + (title.empty() ? "u\"\"" : u16Literal(title)) +
               (w.checkable ? ", true" : ", false");
    }
    if (w.kind == "frame") {
        const std::string shape = attrValue(w, "shape");
        const std::string width = attrValue(w, "lineWidth");
        return ", CtFrame::Shape::k" +
               (shape.empty() ? std::string("Box") : shapeSuffix(shape)) +
               ", " + (width.empty() ? std::string("1") : width);
    }
    if (w.kind == "slider") {
        const bool horizontal = attrValue(w, "orientation") != "vertical";
        return ", CtAbstractSlider::Orientation::k" +
               std::string(horizontal ? "Horizontal" : "Vertical");
    }
    if (w.kind == "scrollbar") {
        const bool horizontal = attrValue(w, "orientation") == "horizontal";
        return ", CtScrollBar::Direction::k" +
               std::string(horizontal ? "Horizontal" : "Vertical");
    }
    return {};
}

/// Emit the W1-b attribute setters (after create, before setChecked).
void emitW1bSetters(std::ostringstream& out, const CtUi6Widget& w,
                    const std::string& ind, const std::string& var) {
    const bool hasRange = w.kind == "slider" || w.kind == "progressbar" ||
                          w.kind == "scrollbar";
    if (hasRange) {
        const std::string lo = attrValue(w, "min");
        const std::string hi = attrValue(w, "max");
        if (!lo.empty() || !hi.empty())
            out << ind << var << "->setRange(" << (lo.empty() ? "0" : lo)
                << ", " << (hi.empty() ? "100" : hi) << ");\n";
    }
    const std::string value = attrValue(w, "value");
    if (!value.empty())
        out << ind << var << "->setValue(" << value << ");\n";
    if (w.kind == "slider") {
        const std::string single = attrValue(w, "singleStep");
        const std::string page = attrValue(w, "pageStep");
        if (!single.empty())
            out << ind << var << "->setSingleStep(" << single << ");\n";
        if (!page.empty())
            out << ind << var << "->setPageStep(" << page << ");\n";
    }
    const std::string visible = attrValue(w, "textVisible");
    if (!visible.empty())
        out << ind << var << "->setTextVisible(" << visible << ");\n";
}

/// The field NAME of an id'd widget (member of the Ct<Name>Ui struct).
std::string fieldName(const CtUi6Widget& w) {
    return w.id; // ids are already lowerCamelCase identifiers
}

/// The generated struct member for a named radio group (UI7 D7).
std::string groupFieldName(const std::string& group) {
    std::string out = "group";
    if (group.empty())
        return out;
    const char first = group.front();
    out.push_back(first >= 'a' && first <= 'z'
                      ? static_cast<char>(first - 'a' + 'A')
                      : first);
    out.append(group.begin() + 1, group.end());
    return out;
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

/// Collect named radio groups in SOURCE order (first occurrence wins).
std::vector<std::string> groupNames(const CtUi6Window& win) {
    std::vector<std::string> out;
    const auto walk = [&](const auto& self, const CtUi6Layout& layout) -> void {
        for (const auto& e : layout.entries) {
            if (e.isLayout) {
                self(self, *e.layout);
                continue;
            }
            const CtUi6Widget& w = e.widget;
            if (w.kind == "radio" && !w.group.empty() &&
                std::find(out.begin(), out.end(), w.group) == out.end())
                out.push_back(w.group);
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
            (w.text.empty() || w.kind == "groupbox")
                ? ""
                : ", " + u16Literal(w.text);
        const std::string groupArg =
            w.group.empty() ? "" : ", ui." + groupFieldName(w.group);
        out << ind << "auto " << var << " = Ct" << kindType(w.kind)
            << "::create(ui.root" << w1bCreateArgs(w) << text << groupArg
            << ");\n";
        if (!w.id.empty())
            out << ind << "ui." << fieldName(w) << " = " << var << ";\n";
        emitW1bSetters(out, w, ind, var);
        if (w.checkable)
            out << ind << var << "->setCheckable(true);\n";
        if (w.checked)
            out << ind << var << "->setChecked(true);\n";
        if (w.tristate)
            out << ind << var << "->setTristate(true);\n";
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
    out << "#include \"ui/ct_button_group.h\"\n";
    out << "#include \"ui/ct_radio_button.h\"\n";
    out << "#include \"ui/ct_tool_button.h\"\n";
    out << "#include \"ui/ct_scroll_bar.h\"\n";
    out << "#include \"ui/ct_frame.h\"\n";
    out << "#include \"ui/ct_group_box.h\"\n";
    out << "#include \"ui/ct_abstract_slider.h\"\n";
    out << "#include \"ui/ct_slider.h\"\n";
    out << "#include \"ui/ct_progress_bar.h\"\n";
    out << "\n";
}

/// Emit the result struct: the root, one strong ref per named group and per
/// id'd widget (UI7 D7 keeps generated groups alive after build returns).
void emitStruct(std::ostringstream& out, const CtUi6Window& win,
                const CtUi6Names& n,
                const std::vector<const CtUi6Widget*>& ids,
                const std::vector<std::string>& groups) {
    out << "namespace crisp::ui {\n";
    out << "\n";
    out << "/// Build the widget tree described by " << win.name
        << ".ui. `parent` is the owner; returns a struct with one strong\n";
    out << "/// reference per named group and per `id` widget.\n";
    out << "struct " << n.structName << " {\n";
    out << "    std::shared_ptr<CtWidgetBase> root;\n";
    for (const std::string& group : groups)
        out << "    std::shared_ptr<CtButtonGroup> " << groupFieldName(group)
            << ";\n";
    for (const CtUi6Widget* w : ids)
        out << "    std::shared_ptr<Ct" << kindType(w->kind) << "> "
            << fieldName(*w) << ";\n";
    out << "};\n";
    out << "\n";
}

/// Emit the inline builder function (prologue + the emitted tree + the
/// epilogue).
void emitBuildFunction(std::ostringstream& out, const CtUi6Window& win,
                       const CtUi6Names& n,
                       const std::vector<std::string>& groups) {
    out << "inline " << n.structName << " " << n.buildFn << "(\n";
    out << "    const std::shared_ptr<CtWidgetBase>& parent) {\n";
    out << "    " << n.structName << " ui;\n";
    out << "    ui.root = CtWidgetBase::create(parent);\n";
    for (const std::string& group : groups)
        out << "    ui." << groupFieldName(group)
            << " = CtButtonGroup::create();\n";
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
    const std::vector<std::string> groups = groupNames(win);
    for (const std::string& group : groups) {
        const std::string field = groupFieldName(group);
        for (const CtUi6Widget* w : ids) {
            if (fieldName(*w) == field)
                throw std::runtime_error(
                    "ui6_builder: radio group field '" + field +
                    "' collides with widget id");
        }
    }
    std::ostringstream out;
    emitPrologue(out, win);
    emitStruct(out, win, n, ids, groups);
    emitBuildFunction(out, win, n, groups);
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
/// by a unique_ptr, and any short write / flush failure throws so the offline
/// tool exits non-zero. The stream is truncated on open, so callers must pass
/// a disposable output path (normally a generated header).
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

/// NOTE: main() is guarded by UI6_BUILDER_NO_MAIN so the unit-test target can
/// compile this TU into itself and bring its own main() (the test harness).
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

/// The OFFLINE tool entry point (U6-D1/D16): reads a .ui file and writes the
/// header for developer review. The second argument is EITHER a directory
/// (the output name derives from the window name) OR a full .h path - the
/// developer passes the exact path, so the committed file can never diverge
/// from the declared window name. Any parse/generation error prints a
/// message to stderr and exits non-zero (section 3.5 contract).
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
            // otherwise the reviewed header would silently differ from the
            // declared window.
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
