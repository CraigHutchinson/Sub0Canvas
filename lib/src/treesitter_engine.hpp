#pragma once

#include "sub0canvas/blocks.hpp"

#include <tree_sitter/api.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <string_view>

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

/// Each outlining thread reuses its parser. Separate trees own the parse results.
inline TSParser* parserFor(const TSLanguage* language)
{
    thread_local Parser parser(ts_parser_new());
    if (!parser || !language) return nullptr;
    if (ts_parser_language(parser.get()) != language && !ts_parser_set_language(parser.get(), language)) return nullptr;
    return parser.get();
}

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

/// One recent tree per outlining thread. Match bytes as well as the grammar so edits cannot reuse a stale tree.
class RecentParse
{
public:
    static constexpr std::size_t maxInputBytes = 256 * 1024;

    const Tree& get(TSParser* parser, std::string_view text)
    {
        const auto* grammar = ts_parser_language(parser);
        if (tree_ && grammar_ == grammar && text_ == text) return tree_;
        auto parsed = parse(parser, text);
        text_.assign(text);
        grammar_ = grammar;
        tree_ = std::move(parsed);
        return tree_;
    }

private:
    std::string text_;
    const TSLanguage* grammar_ = nullptr;
    Tree tree_;
};

/// What the grammars call their strings and comments.
inline bool quotes(std::string_view kind)
{
    for (const std::string_view part : {"string", "comment", "Comment", "heredoc", "text_block", "scalar", "bracket_argument", "quoted_argument",
                                        "quoted_attribute_value", "CData"})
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

struct Language
{
    std::string_view version;
    const TSLanguage* (*grammar)();
    void (*project)(TSParser*, const Tree&, std::string_view, OutlineDetail, Outline&);
};

/// The registry adapter shared by Tree-sitter languages. Each projection owns its recovery and node mapping.
class Provider final : public OutlineProvider
{
public:
    explicit Provider(Language language) : language_(language) {}
    std::string name() const override { return std::string(language_.version); }
    Outline outline(std::string_view text) const override { return outline(text, OutlineDetail::blocks); }
    Outline outline(std::string_view text, OutlineDetail detail) const override
    {
        Outline out;
        out.provider = name();
        auto* parser = parserFor(language_.grammar());
        if (!parser || !fitsOffsets(text)) {
            out.partial = true;
            return out;
        }
        Tree uncached;
        thread_local RecentParse recent;
        const Tree* tree = nullptr;
        if (detail == OutlineDetail::foldTargets && text.size() <= RecentParse::maxInputBytes) {
            tree = &recent.get(parser, text);
        } else {
            uncached = parse(parser, text);
            tree = &uncached;
        }
        if (!*tree) {
            out.partial = true;
            return out;
        }
        language_.project(parser, *tree, text, detail, out);
        if (text.contains("region")) listQuotedLines(*tree, out);
        return out;
    }

private:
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
