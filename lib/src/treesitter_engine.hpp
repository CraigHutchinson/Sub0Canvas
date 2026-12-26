#pragma once

#include "sub0canvas/blocks.hpp"

#include "region_markers.hpp"
#include "scan.hpp"

#include <tree_sitter/api.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas::detail::syntax {

struct ParserDelete { void operator()(TSParser* p) const { ts_parser_delete(p); } };
struct TreeDelete { void operator()(TSTree* t) const { ts_tree_delete(t); } };
using Parser = std::unique_ptr<TSParser, ParserDelete>;
using Tree = std::unique_ptr<TSTree, TreeDelete>;

inline Tree parse(TSParser* parser, std::string_view text)
{
    return Tree(ts_parser_parse_string(parser, nullptr, text.data(), static_cast<std::uint32_t>(text.size())));
}

inline bool damaged(const Tree& tree) { return !tree || ts_node_has_error(ts_tree_root_node(tree.get())); }

inline int lineOf(TSPoint p) { return static_cast<int>(p.row) + 1; }

/// The line `node` ends on, within a text of `lines` lines: a node that damage runs past the final newline ends on the last line.
inline int endLine(TSNode node, std::size_t lines) { return std::min(lineOf(ts_node_end_point(node)), static_cast<int>(lines)); }

inline std::string_view kindOf(TSNode node)
{
    return ts_node_is_null(node) ? std::string_view{} : ts_node_type(node);
}

/// The first line of a declaration whose first node is `node`, which starts on line `first`, with the comment lines directly above it: a run of comments each
/// on lines of its own and no blank line between them and the declaration (R-BLK-6, DECISIONS.md section 9). A comment that ends a line of earlier code is that code's.
inline int withDocComments(TSNode node, int first, const std::vector<std::string_view>& lines)
{
    for (auto previous = ts_node_prev_sibling(node); !ts_node_is_null(previous); previous = ts_node_prev_sibling(previous)) {
        if (!kindOf(previous).contains("comment")) break;
        const auto begin = ts_node_start_point(previous);
        int to = lineOf(ts_node_end_point(previous));
        const int from = lineOf(begin);
        if (ts_node_end_point(previous).column == 0 && to > from) --to;   // a line comment some grammars end after its newline
        if (to + 1 != first || static_cast<std::size_t>(from) > lines.size()) break;
        const auto written = lines[static_cast<std::size_t>(from - 1)];
        if (written.substr(0, begin.column).find_first_not_of(" \t") != std::string_view::npos) break;
        if (written.contains("#region") || written.contains("#endregion") || written.contains("# region") || written.contains("# endregion")) break;   // a marker is no doc comment
        first = from;
    }
    return first;
}

inline std::string_view sourceOf(TSNode node, std::string_view text)
{
    if (ts_node_is_null(node)) return {};
    const auto first = ts_node_start_byte(node);
    return text.substr(first, ts_node_end_byte(node) - first);
}

/// The child in field `name`; null for a null node, which the C API would dereference.
inline TSNode field(TSNode node, std::string_view name)
{
    return ts_node_is_null(node) ? TSNode{} : ts_node_child_by_field_name(node, name.data(), static_cast<std::uint32_t>(name.size()));
}

/// The first named child of `kind`, for grammars that do not name the field.
inline TSNode namedChild(TSNode parent, std::string_view kind)
{
    if (ts_node_is_null(parent)) return {};
    for (auto child = ts_node_named_child(parent, 0); !ts_node_is_null(child); child = ts_node_next_named_sibling(child))
        if (kindOf(child) == kind) return child;
    return {};
}

struct Cursor
{
    explicit Cursor(const Tree& tree) : at(ts_tree_cursor_new(ts_tree_root_node(tree.get()))) {}
    ~Cursor() { ts_tree_cursor_delete(&at); }
    Cursor(const Cursor&) = delete;
    Cursor& operator=(const Cursor&) = delete;
    TSTreeCursor at;
};

/// A parser borrowed from a process-wide pool, set to `language`, and returned when it goes out of scope; `get()` is null when there is none to be had.
/// Not thread_local, for the reason given at json_util.hpp's pool. Separate trees own the parse results.
class PooledParser
{
public:
    explicit PooledParser(const TSLanguage* language)
    {
        {
            const std::scoped_lock lock{pool().mutex};
            if (!pool().free.empty()) {
                parser_ = std::move(pool().free.back());
                pool().free.pop_back();
            }
        }
        if (!parser_) parser_.reset(ts_parser_new());
        ready_ = parser_ && language && (ts_parser_language(parser_.get()) == language || ts_parser_set_language(parser_.get(), language));
    }
    ~PooledParser()
    {
        if (!parser_) return;
        const std::scoped_lock lock{pool().mutex};
        pool().free.push_back(std::move(parser_));
    }
    PooledParser(const PooledParser&) = delete;
    PooledParser& operator=(const PooledParser&) = delete;
    [[nodiscard]] TSParser* get() const { return ready_ ? parser_.get() : nullptr; }

private:
    struct Pool
    {
        std::mutex mutex;
        std::vector<Parser> free;   ///< at most the peak number of parses at once
    };
    static Pool& pool()
    {
        static Pool p;
        return p;
    }
    Parser parser_;
    bool ready_ = false;
};

inline PooledParser parserFor(const TSLanguage* language) { return PooledParser(language); }

inline bool fitsOffsets(std::string_view text)
{
    return text.size() < std::numeric_limits<std::uint32_t>::max() / 2;
}

/// Walk in source order. Deeply nested syntax does not grow the C++ stack.
template<class Visit>
void walk(const Tree& tree, Visit visit)
{
    if (!tree) return;
    Cursor cursor(tree);
    for (;;) {
        visit(ts_tree_cursor_current_node(&cursor.at));
        if (ts_tree_cursor_goto_first_child(&cursor.at)) continue;
        while (!ts_tree_cursor_goto_next_sibling(&cursor.at))
            if (!ts_tree_cursor_goto_parent(&cursor.at)) return;
    }
}

/// The line (0-based) of the first thing the parser could not read.
inline int firstErrorLine(const Tree& tree)
{
    if (!tree) return 0;
    Cursor cursor(tree);
    while (!ts_node_is_error(ts_tree_cursor_current_node(&cursor.at)) && ts_tree_cursor_goto_first_child(&cursor.at)) {
        bool found = false;
        do {
            const TSNode child = ts_tree_cursor_current_node(&cursor.at);
            found = ts_node_has_error(child) || ts_node_is_missing(child);
        } while (!found && ts_tree_cursor_goto_next_sibling(&cursor.at));
        if (!found) {
            ts_tree_cursor_goto_parent(&cursor.at);
            break;
        }
    }
    return static_cast<int>(ts_node_start_point(ts_tree_cursor_current_node(&cursor.at)).row);
}

/// The trees of the last few texts read for fold targets, shared by every thread. Bytes and grammar must both match, so an edit never meets a stale tree.
/// What is given out is a copy, which shares the nodes and may be read while another thread reads its own.
class RecentParses
{
public:
    static constexpr std::size_t maxInputBytes = 256 * 1024;
    static constexpr std::size_t slots = 4;

    /// The tree held for these bytes and this grammar, or null. Keeps nothing.
    static Tree find(const TSLanguage* grammar, std::string_view text)
    {
        auto& [mutex, held] = cache();
        const std::scoped_lock lock{mutex};
        for (auto at = held.begin(); at != held.end(); ++at) {
            if (at->grammar != grammar || at->text != text) continue;
            std::rotate(held.begin(), at, at + 1);   // the newest first
            return Tree(ts_tree_copy(held.front().tree.get()));
        }
        return {};
    }

    static void keep(const TSLanguage* grammar, std::string_view text, const Tree& tree)
    {
        if (!tree || text.size() > maxInputBytes) return;
        Entry entry{grammar, std::string(text), Tree(ts_tree_copy(tree.get()))};
        auto& [mutex, held] = cache();
        const std::scoped_lock lock{mutex};
        if (held.size() == slots) held.pop_back();
        held.insert(held.begin(), std::move(entry));
    }

private:
    struct Entry
    {
        const TSLanguage* grammar;
        std::string text;
        Tree tree;
    };
    struct Cache
    {
        std::mutex mutex;
        std::vector<Entry> held;
    };
    static Cache& cache()
    {
        static Cache c;
        return c;
    }
};

/// What the grammars call their strings and comments.
inline bool quotes(std::string_view kind)
{
    if (kind == "quoted_argument") return true;   // by name: `unquoted_argument` holds it
    for (const std::string_view part : {"string", "comment", "Comment", "heredoc", "text_block", "scalar", "bracket_argument", "quoted_attribute_value", "CData"})
        if (kind.contains(part)) return !kind.starts_with("concatenated");   // a comment between joined strings is a comment
    return false;
}

inline void listQuotedLines(const Tree& tree, Outline& out)
{
    walk(tree, [&](TSNode node) {
        const auto start = ts_node_start_point(node), end = ts_node_end_point(node);
        const int from = lineOf(start) + 1, to = end.column > 0 ? lineOf(end) : lineOf(end) - 1;
        if (from > to || !ts_node_is_named(node) || !quotes(kindOf(node))) return;
        if (out.quoted.empty() || to > out.quoted.back().second) out.quoted.emplace_back(from, to);   // one inside the last adds nothing
    });
}

/// The words of a page or document, which use nothing.
inline bool prose(std::string_view kind) { return kind == "text" || kind == "CharData" || kind == "inline" || kind == "raw_text"; }

/// The grammars' nodes for a member or scoped access, whose last part is the name used.
inline bool accesses(std::string_view kind)
{
    for (const std::string_view access : {"attribute", "member_expression", "nested_identifier", "nested_type_identifier", "field_expression",
                                          "qualified_identifier", "template_function", "template_method", "selector_expression", "qualified_type",
                                          "scoped_identifier", "scoped_type_identifier", "generic_function", "field_access", "member_access_expression",
                                          "qualified_name", "generic_name", "member_binding_expression", "navigation_expression", "navigation_suffix",
                                          "member_access", "command_name"})
        if (kind == access) return true;
    return false;
}

struct Ancestor { TSNode node; std::string_view field; };

/// What the place of the name node says it is used as. `path` runs from the root to it.
inline NameUse useAt(const std::vector<Ancestor>& path, std::string_view text, bool powershell)
{
    NameUse use;
    const TSNode leaf = path.back().node;
    use.line = lineOf(ts_node_start_point(leaf));
    use.column = static_cast<int>(ts_node_start_point(leaf).column) + 1;
    std::size_t top = path.size() - 1;   // the whole access the name ends
    while (top > 0) {
        const TSNode parent = path[top - 1].node, node = path[top].node;
        const auto kind = kindOf(parent);
        const bool last = ts_node_end_byte(node) == ts_node_end_byte(parent);
        const bool beforeArguments = (kind.starts_with("template_") || kind.starts_with("generic_")) && ts_node_start_byte(node) == ts_node_start_byte(parent);
        if (!accesses(kind) || !(last || beforeArguments)) break;
        --top;
    }
    const TSNode whole = path[top].node;
    std::string_view qualifier = text.substr(ts_node_start_byte(whole), ts_node_start_byte(leaf) - ts_node_start_byte(whole));
    const TSNode object = top > 0 ? field(path[top - 1].node, "object") : TSNode{};
    if (qualifier.empty() && !ts_node_is_null(object) && !ts_node_eq(object, whole) && path[top].field == "name") qualifier = sourceOf(object, text);
    for (bool cut = true; cut && !qualifier.empty();) {
        cut = false;
        for (const std::string_view separator : {"::", "->", "?.", ".", " ", "\n", "\t"})
            if (qualifier.ends_with(separator)) {
                use.scoped = use.scoped || separator == "::";
                qualifier.remove_suffix(separator.size());
                cut = true;
                break;
            }
    }
    use.qualifier = std::string(qualifier);

    for (const auto& ancestor : path) {
        const auto kind = kindOf(ancestor.node);
        if (kind.contains("import") || kind.contains("using_") || kind == "use_declaration" || kind == "alias_declaration" || kind == "preproc_include") {
            use.kind = NameUse::Kind::import;
            return use;
        }
    }
    const auto parent = top > 0 ? kindOf(path[top - 1].node) : std::string_view{};
    const auto role = path[top].field;
    const bool callee = role == "function" || role == "name" || role == "method" || role == "macro" || role == "command_name" ||
                        (role.empty() && top > 0 && ts_node_start_byte(path[top - 1].node) == ts_node_start_byte(whole));
    if (callee && (parent.contains("call") || parent.contains("invocation") || parent == "invokation_expression" || parent == "normal_command" ||
                   parent == "command" || (powershell && parent == "command_name_expr"))) {
        use.kind = NameUse::Kind::call;
    } else if (kindOf(leaf).contains("type") || role == "type" || parent == "type" || parent.contains("_type") || parent.contains("type_") ||
               parent == "new_expression" || parent == "object_creation_expression" || parent == "base_class_clause" || parent == "superclass") {
        use.kind = NameUse::Kind::type;
    }
    return use;
}

/// True when `[firstNode, lastNode]` is error-free, ends on `lastLine`, and shares its first and last lines only with whitespace.
inline bool spansWholeLines(TSNode firstNode, TSNode lastNode, int lastLine, const std::vector<std::string_view>& lines)
{
    const auto begin = ts_node_start_point(firstNode), end = ts_node_end_point(lastNode);
    return !ts_node_has_error(firstNode) && !ts_node_has_error(lastNode) && lastLine == lineOf(end) &&
        begin.row < lines.size() && end.row < lines.size() &&
        lines[begin.row].substr(0, begin.column).find_first_not_of(" \t") == std::string_view::npos &&
        lines[end.row].substr(end.column).find_first_not_of(" \t\r") == std::string_view::npos;
}

/// The names a grammar leaves inside one node, found by their text: a macro's body, an event handler, a name interpolated into a string.
inline void readTextUses(TSNode node, std::string_view text, std::string_view name, bool foldCase, std::string_view sigil, SyntaxNames& out,
                         bool braced = true)
{
    const auto word = [](char c) { return c == '_' || std::isalnum(static_cast<unsigned char>(c)) || static_cast<unsigned char>(c) >= 0x80; };
    const auto lower = [foldCase](char c) { return foldCase ? scan::asciiLowerChar(c) : c; };
    const std::size_t from = ts_node_start_byte(node), to = ts_node_end_byte(node);
    int line = lineOf(ts_node_start_point(node));
    std::size_t lineStart = from - ts_node_start_point(node).column, counted = from;
    for (std::size_t at = from; at + name.size() <= to; ++at) {
        if (!std::ranges::equal(text.substr(at, name.size()), name, [&](char a, char b) { return lower(a) == lower(b); })) continue;
        const std::size_t end = at + name.size();
        if ((at > from && word(text[at - 1]) && word(name.front())) || (end < to && word(text[end]) && word(name.back()))) continue;
        if (!sigil.empty()) {
            const auto before = text.substr(from, at - from);
            if (!before.ends_with(sigil) && !(braced && before.ends_with(std::string(sigil) + "{"))) continue;
        }
        for (; counted < at; ++counted)
            if (text[counted] == '\n') {
                ++line;
                lineStart = counted + 1;
            }
        NameUse use;
        use.line = line;
        use.column = static_cast<int>(at - lineStart) + 1;
        use.kind = end < to && text[end] == '(' ? NameUse::Kind::call : NameUse::Kind::reference;
        out.uses.push_back(std::move(use));
    }
}

/// Reads `node` for uses that are not identifier nodes; true when it has taken the whole node.
inline bool otherUses(TSNode node, std::string_view kind, std::string_view text, std::string_view name, std::string_view language, SyntaxNames& out)
{
    const bool powershell = language == "powershell";
    if (kind == "preproc_arg") {
        readTextUses(node, text, name, false, "", out);
        return true;
    }
    if (kind == "attribute" && language == "html") {
        if (sourceOf(node, text).starts_with("on")) readTextUses(node, text, name, false, "", out);
        return false;
    }
    if (powershell && (kind == "variable" || kind.starts_with("expandable_"))) {
        const bool code = kind != "variable" && sourceOf(node, text).contains("$(");   // a `$( )` inside holds any code
        readTextUses(node, text, name, true, code || kind == "variable" ? "" : "$", out);
        return true;
    }
    // `$name` in a Kotlin string; `` holds code, which the tree reads itself.
    if (language == "kotlin" && (kind == "string_literal" || kind == "multiline_string_literal" || kind == "line_string_literal"))
        readTextUses(node, text, name, false, "$", out, false);
    return false;
}

/// Whether `written` is `name`, spaces apart: `operator +` and `~ A` are written either way.
inline bool sameSpelling(std::string_view written, std::string_view name)
{
    std::size_t at = 0;
    for (const char c : written) {
        if (c == ' ') continue;
        while (at < name.size() && name[at] == ' ') ++at;
        if (at == name.size() || name[at++] != c) return false;
    }
    return at == name.size();
}

/// Walks the tree once for the comments, docstrings and places `name` is written. Strings are entered, for the code interpolated in them.
inline void readNames(const Tree& tree, std::string_view text, std::string_view name, std::string_view language, SyntaxNames& out)
{
    const bool foldCase = language == "cmake" || language == "powershell";
    if (!tree) return;
    Cursor cursor(tree);
    std::vector<Ancestor> path;
    const auto same = [&](std::string_view written) {
        return written.size() == name.size() && std::ranges::equal(written, name, [foldCase](char a, char b) {
            if (!foldCase) return a == b;
            return scan::asciiLowerChar(a) == scan::asciiLowerChar(b);
        });
    };
    const auto startsLine = [&](TSNode node) {
        auto at = ts_node_start_byte(node);
        while (at > 0 && (text[at - 1] == ' ' || text[at - 1] == '\t')) --at;
        return at == 0 || text[at - 1] == '\n';
    };
    for (;;) {
        const TSNode node = ts_tree_cursor_current_node(&cursor.at);
        const char* role = ts_tree_cursor_current_field_name(&cursor.at);
        path.push_back({node, role ? role : ""});
        const auto kind = kindOf(node);
        const bool comment = ts_node_is_named(node) && (kind.contains("comment") || kind == "Comment");
        const int from = lineOf(ts_node_start_point(node));
        const auto end = ts_node_end_point(node);
        const int to = end.column > 0 ? lineOf(end) : lineOf(end) - 1;   // some grammars give a line comment its newline
        if (comment && startsLine(node)) out.comments.emplace_back(from, std::max(from, to));
        if (kind == "string" && path.size() > 3 && kindOf(path[path.size() - 2].node) == "expression_statement" &&
            kindOf(path[path.size() - 3].node) == "block" && startsLine(node))
            out.docstrings.emplace_back(from, std::max(from, to));
        bool taken = false;
        if (!name.empty() && !comment && ts_node_is_named(node)) {
            taken = otherUses(node, kind, text, name, language, out);
            const bool spelled = (kind == "operator_name" || kind == "destructor_name") && sameSpelling(sourceOf(node, text), name);
            if (!taken && (spelled || (ts_node_child_count(node) == 0 && !quotes(kind) && !prose(kind) && same(sourceOf(node, text)))))
                out.uses.push_back(useAt(path, text, language == "powershell"));
        }
        if (!comment && !taken && ts_tree_cursor_goto_first_child(&cursor.at)) continue;
        path.pop_back();
        while (!ts_tree_cursor_goto_next_sibling(&cursor.at)) {
            if (!ts_tree_cursor_goto_parent(&cursor.at)) return;
            path.pop_back();
        }
    }
}

/// The kind lists of `IdentityKinds`, in one place so that two languages of one shape cannot drift.
namespace kinds {
inline constexpr std::string_view kFunction[] = {"function"};
inline constexpr std::string_view kCallable[] = {"function", "method"};
inline constexpr std::string_view kClass[] = {"class"};
inline constexpr std::string_view kContainers[] = {"class", "enum", "interface", "namespace", "struct", "union"};
inline constexpr std::string_view kElement[] = {"element"};
inline constexpr std::string_view kStyle[] = {"namespace", "rule"};
inline constexpr std::string_view kHeading[] = {"heading"};
inline constexpr std::string_view kProperty[] = {"property"};
}  // namespace kinds

struct Language
{
    std::string_view version;
    const TSLanguage* (*grammar)();
    void (*project)(TSParser*, const Tree&, std::string_view, OutlineDetail, Outline&);
    /// Parse a text that does not end its last line as if it did, for a grammar that is slow at the end of such a text.
    bool closeLastLine = false;
    IdentityKinds identity{};   ///< what a document's identity policy may name
};

/// The registry adapter shared by Tree-sitter languages. Each projection owns its recovery and node mapping.
class Provider final : public OutlineProvider
{
public:
    explicit Provider(Language language) : language_(language) {}
    bool names(std::string_view text, std::string_view name, SyntaxNames& out) const override
    {
        std::string closed;
        text = whole(text, closed);
        const auto lease = parserFor(language_.grammar());
        TSParser* parser = lease.get();
        if (!parser || !fitsOffsets(text)) return false;
        auto language = language_.version.substr(0, language_.version.find('@'));
        language.remove_prefix(std::min(language.size(), std::string_view("treesitter-").size()));
        readNames(parse(parser, text), text, name, language, out);
        return true;
    }
    std::optional<std::size_t> syntaxErrors(std::string_view text) const override
    {
        std::string closed;
        text = whole(text, closed);
        const auto lease = parserFor(language_.grammar());
        TSParser* parser = lease.get();
        if (!parser || !fitsOffsets(text)) return std::nullopt;
        const Tree tree = parse(parser, text);
        if (!tree) return std::nullopt;
        std::size_t errors = 0;
        if (ts_node_has_error(ts_tree_root_node(tree.get())))
            walk(tree, [&](TSNode node) { errors += ts_node_is_error(node) || ts_node_is_missing(node); });
        return errors;
    }
    std::string name() const override { return std::string(language_.version); }
    IdentityKinds identityKinds() const override { return language_.identity; }
    Outline outline(std::string_view text) const override { return outline(text, OutlineDetail::blocks); }
    Outline outline(std::string_view text, OutlineDetail detail) const override
    {
        std::string closed;
        text = whole(text, closed);
        Outline out;
        out.provider = name();
        const auto lease = parserFor(language_.grammar());
        TSParser* parser = lease.get();
        if (!parser || !fitsOffsets(text)) {
            out.partial = true;
            return out;
        }
        // Fold targets keep their tree; a blocks outline takes it when it is there and keeps none, so indexing a history holds no file. A caller that wants
        // both of one text asks for the targets first, and parses once.
        Tree tree = RecentParses::find(language_.grammar(), text);
        if (!tree) {
            tree = parse(parser, text);
            if (detail == OutlineDetail::foldTargets) RecentParses::keep(language_.grammar(), text, tree);
        }
        if (!tree) {
            out.partial = true;
            return out;
        }
        language_.project(parser, tree, text, detail, out);
        if (sub0canvas::detail::writesRegionMarker(text)) listQuotedLines(tree, out);
        return out;
    }

private:
    std::string_view whole(std::string_view text, std::string& closed) const
    {
        if (!language_.closeLastLine || text.empty() || text.back() == '\n') return text;
        closed.assign(text);
        closed += '\n';
        return closed;
    }

    Language language_;
};

}  // namespace sub0canvas::detail::syntax

namespace sub0canvas::detail {

/// The languages built on this engine, one provider each, shared by every registry.
const OutlineProvider& treeSitterPythonProvider();
const OutlineProvider& treeSitterCMakeProvider();
const OutlineProvider& treeSitterCProvider();
const OutlineProvider& treeSitterCppProvider();
const OutlineProvider& treeSitterJavaScriptProvider();
const OutlineProvider& treeSitterHtmlProvider();
const OutlineProvider& treeSitterCssProvider();
const OutlineProvider& treeSitterJsonProvider();
const OutlineProvider& treeSitterMarkdownProvider();
const OutlineProvider& treeSitterTypeScriptProvider();
const OutlineProvider& treeSitterTsxProvider();
const OutlineProvider& treeSitterGoProvider();
const OutlineProvider& treeSitterRustProvider();
const OutlineProvider& treeSitterJavaProvider();
const OutlineProvider& treeSitterCSharpProvider();
const OutlineProvider& treeSitterKotlinProvider();
const OutlineProvider& treeSitterSwiftProvider();
const OutlineProvider& treeSitterObjCProvider();
const OutlineProvider& treeSitterBashProvider();
const OutlineProvider& treeSitterPowerShellProvider();
const OutlineProvider& treeSitterYamlProvider();
const OutlineProvider& treeSitterTomlProvider();
const OutlineProvider& treeSitterXmlProvider();

}  // namespace sub0canvas::detail
