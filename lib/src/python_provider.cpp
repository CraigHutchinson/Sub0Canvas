#include "sub0canvas/blocks.hpp"

#include "outline_targets.hpp"
#include "scan.hpp"
#include "treesitter_engine.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

extern "C" const TSLanguage* tree_sitter_python(void);

namespace sub0canvas {
namespace {

using View = std::string_view;
using detail::syntax::Tree;
using detail::syntax::damaged;
using detail::syntax::field;
using detail::syntax::lineOf;
using detail::syntax::parse;

constexpr std::size_t kMaxRecovered = 256 * 1024;   ///< damaged text past this many bytes is not parsed piece by piece
constexpr int kMaxSplits = 8;     ///< how many indent levels damaged text is cut into
constexpr View kFunctionNode = "function_definition";
constexpr View kClassNode = "class_definition";
constexpr View kDecoratedNode = "decorated_definition";

constexpr int kMaxRepairs = 40;   ///< how many lines of one damaged piece are tried; with kMaxSplits this bounds the work to a multiple of the text

/// One `def` or `class` the parser saw. Lines are 1-based in the whole text.
struct Declaration
{
    bool function;
    std::string name;
    int first, nameLine, bodyFrom, last;
    bool wholeLines = false;   ///< nothing but indentation before it on its first line, and nothing after it on its last
};

/// The end of the last token of `node` that is not a comment: the grammar counts a comment on a block's last line as part of the block.
std::uint32_t codeEnd(TSNode node)
{
    for (std::uint32_t i = ts_node_child_count(node); i > 0; --i)
        if (const TSNode child = ts_node_child(node, i - 1); View(ts_node_type(child)) != "comment" && ts_node_end_byte(child) > ts_node_start_byte(child))
            return codeEnd(child);
    return ts_node_end_byte(node);
}

/// Whether only blanks share a line with the bytes `[from, to)`, before their start and after their end.
bool standsAlone(View text, std::uint32_t from, std::uint32_t to)
{
    for (std::size_t i = from; i > 0 && text[i - 1] != '\n'; --i)
        if (text[i - 1] != ' ' && text[i - 1] != '\t') return false;
    if (to > 0 && text[to - 1] == '\n') return true;
    for (std::size_t i = to; i < text.size() && text[i] != '\n'; ++i)
        if (text[i] != ' ' && text[i] != '\t' && text[i] != '\r') return false;
    return true;
}

/// The declarations of `tree`, parsed from `text`, shifted down by `offset` lines. Walks with a cursor: nesting depth in the source never becomes stack depth.
void collect(const Tree& tree, View text, int offset, std::vector<Declaration>& out)
{
    if (!tree) return;
    std::uint32_t decoratedByte = 0, decoratedEnd = 0;
    int decorated = 0;   // the first line of the decorators waiting for their definition (asking a node for its parent walks down from the root each time)
    detail::syntax::walk(tree, [&](TSNode node) {
        if (decorated > 0 && ts_node_start_byte(node) >= decoratedEnd) {
            decorated = 0;
            decoratedEnd = 0;
        }
        const View type = ts_node_type(node);
        if (type == kDecoratedNode) {
            decorated = lineOf(ts_node_start_point(node));
            decoratedByte = ts_node_start_byte(node);
            decoratedEnd = ts_node_end_byte(node);
        }
        if (const bool function = type == kFunctionNode; function || type == kClassNode) {
            const TSNode name = field(node, "name"), body = field(node, "body");
            if (!ts_node_is_null(name)) {
                const bool applyDecorated = decorated > 0 && ts_node_end_byte(node) <= decoratedEnd;
                const TSPoint end = ts_node_end_point(node);
                const int at = lineOf(ts_node_start_point(node));
                const int last = end.column == 0 && end.row > 0 ? static_cast<int>(end.row) : lineOf(end);
                out.push_back({function, std::string(text.substr(ts_node_start_byte(name), ts_node_end_byte(name) - ts_node_start_byte(name))),
                               (applyDecorated ? decorated : at) + offset, at + offset, (ts_node_is_null(body) ? at : lineOf(ts_node_start_point(body))) + offset,
                               last + offset, standsAlone(text, applyDecorated ? decoratedByte : ts_node_start_byte(node), codeEnd(node))});
            }
            decorated = 0;
            decoratedEnd = 0;
        }
    });
}

std::string joined(const std::vector<View>& lines)
{
    std::string text;
    for (const View line : lines) {
        text += line;
        text += '\n';
    }
    return text;
}

/// The indentation of a line in characters, or -1 for a blank one.
int indentOf(View line)
{
    const auto at = line.find_first_not_of(" \t\r\f");
    return at == View::npos ? -1 : static_cast<int>(at);
}

bool declares(View line)
{
    const int at = indentOf(line);
    if (at < 0) return false;
    const View t = line.substr(static_cast<std::size_t>(at));
    return t.starts_with("def ") || t.starts_with("class ") || t.starts_with("async def ") || t.starts_with("@");
}

int count(View line, View what)
{
    int n = 0;
    for (std::size_t at = 0; (at = line.find(what, at)) != View::npos; at += what.size()) ++n;
    return n;
}

/// Whether a line could have left something open: an odd number of triple quotes, or brackets that do not pair up on it.
bool leavesOpen(View line)
{
    if (count(line, R"(""")") % 2 || count(line, "'''") % 2) return true;
    int open = 0;
    for (const char c : line) open += (c == '(' || c == '[' || c == '{') - (c == ')' || c == ']' || c == '}');
    return open != 0;
}

void recover(TSParser* parser, const std::vector<View>& lines, int offset, int splits, std::vector<Declaration>& out);

/// `lines` cut where a declaration starts at `level`, a declaration keeping its decorators. The first cut is 0.
std::vector<std::size_t> cutsAt(const std::vector<View>& lines, int level)
{
    std::vector<std::size_t> cuts{0};
    for (std::size_t i = 1; i < lines.size(); ++i) {
        if (!declares(lines[i]) || indentOf(lines[i]) != level) continue;
        std::size_t from = i;
        while (from > 1 && indentOf(lines[from - 1]) == level && lines[from - 1][static_cast<std::size_t>(level)] == '@') --from;
        if (from > cuts.back()) cuts.push_back(from);
    }
    return cuts;
}

/// The last line (0-based) under the header at `header`: indented deeper than it, ignoring blank lines.
std::size_t lastUnder(const std::vector<View>& lines, std::size_t header)
{
    std::size_t last = header;
    for (std::size_t i = header + 1; i < lines.size(); ++i) {
        if (indentOf(lines[i]) < 0) continue;
        if (indentOf(lines[i]) <= indentOf(lines[header])) break;
        last = i;
    }
    return last;
}

/// The lines before the first cut inside a declaration, closed by a `pass`: a declaration whose body takes that `pass` is the one that was cut into pieces,
/// and runs as far as the lines under its header do.
void recoverHead(TSParser* parser, const std::vector<View>& head, const std::vector<View>& whole, View indent, int offset, std::vector<Declaration>& out)
{
    const std::string text = joined(head) + std::string(indent) + "pass\n";
    std::vector<Declaration> found;
    collect(parse(parser, text), text, offset, found);
    const int closing = offset + static_cast<int>(head.size()) + 1;
    for (Declaration& d : found) {
        if (d.last >= closing) d.last = offset + static_cast<int>(lastUnder(whole, static_cast<std::size_t>(d.nameLine - offset - 1))) + 1;
        out.push_back(std::move(d));
    }
}

/// Keep recognizable definitions in a piece that the parser could not repair.
void unreadable(const Tree& tree, View text, int offset, std::vector<Declaration>& out)
{
    std::vector<Declaration> seen;
    collect(tree, text, offset, seen);
    for (Declaration& d : seen)
        if (!d.function) out.push_back(std::move(d));
    const auto lines = scan::splitViews(text);
    std::string literal;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const bool code = literal.empty();
        scan::trackMultiline(lines[i], false, true, literal);
        if (!code) continue;
        const int indent = indentOf(lines[i]);
        if (indent < 0) continue;
        View line = lines[i].substr(static_cast<std::size_t>(indent));
        if (line.starts_with("async ")) line.remove_prefix(6);
        if (!line.starts_with("def ")) continue;
        line.remove_prefix(4);
        const auto start = line.find_first_not_of(" \t");
        if (start == line.npos) continue;
        line.remove_prefix(start);
        const auto name = line.substr(0, line.find_first_of(" \t([:\r"));
        if (name.empty()) continue;
        const auto last = lastUnder(lines, i);
        auto first = i;
        while (first > 0 && indentOf(lines[first - 1]) == indent &&
               lines[first - 1][static_cast<std::size_t>(indent)] == '@') --first;
        out.push_back({true, std::string(name), offset + static_cast<int>(first) + 1, offset + static_cast<int>(i) + 1,
                       offset + static_cast<int>(std::min(i + 1, last)) + 1, offset + static_cast<int>(last) + 1});
    }
}

/// Set aside one line that could have left something open, nearest the error first, until the text reads cleanly; false when none of `limit` lines does it.
bool repaired(TSParser* parser, std::vector<View> lines, const Tree& tree, int limit, int offset, std::vector<Declaration>& out)
{
    const int error = detail::syntax::firstErrorLine(tree);
    std::vector<int> candidates;
    for (int i = 0; i < static_cast<int>(lines.size()); ++i)
        if (const View line = lines[static_cast<std::size_t>(i)]; leavesOpen(line) && !declares(line)) candidates.push_back(i);   // never the header being typed
    std::ranges::stable_sort(candidates, {}, [&](int i) { return std::abs(i - error); });
    if (std::cmp_greater(candidates.size(), limit)) candidates.resize(static_cast<std::size_t>(limit));
    for (const int i : candidates) {
        const View kept = lines[static_cast<std::size_t>(i)];
        const std::string replacement = std::string(kept.substr(0, static_cast<std::size_t>(std::max(indentOf(kept), 0)))) + "pass";
        lines[static_cast<std::size_t>(i)] = replacement;
        const std::string tried = joined(lines);
        lines[static_cast<std::size_t>(i)] = kept;
        if (const Tree again = parse(parser, tried); !damaged(again)) {
            collect(again, tried, offset, out);
            return true;
        }
    }
    return false;
}

/// The declarations of text that may not parse: cut at the declarations of one indent so damage stays in its piece, one level deeper inside a damaged piece, and
/// only then change a line. Line numbers never move. A cut is made on the text of a line, so in damaged text a `def` inside a string can be read as one.
void recover(TSParser* parser, const std::vector<View>& lines, int offset, int splits, std::vector<Declaration>& out)
{
    const std::string text = joined(lines);
    const Tree tree = parse(parser, text);
    if (!damaged(tree)) {
        collect(tree, text, offset, out);
        return;
    }
    int level = std::numeric_limits<int>::max();
    for (std::size_t i = 1; i < lines.size(); ++i)
        if (declares(lines[i])) level = std::min(level, indentOf(lines[i]));
    const auto cuts = level == std::numeric_limits<int>::max() ? std::vector<std::size_t>{0} : cutsAt(lines, level);
    if (splits >= kMaxSplits || cuts.size() < 2) {
        if (!repaired(parser, lines, tree, kMaxRepairs, offset, out)) unreadable(tree, text, offset, out);
        return;
    }
    for (std::size_t k = 0; k < cuts.size(); ++k) {
        const std::size_t to = k + 1 < cuts.size() ? cuts[k + 1] : lines.size();
        std::vector<View> part(lines.begin() + static_cast<std::ptrdiff_t>(cuts[k]), lines.begin() + static_cast<std::ptrdiff_t>(to));
        if (k == 0 && level > 0) {
            recoverHead(parser, part, lines, lines[cuts[1]].substr(0, static_cast<std::size_t>(level)), offset, out);
            continue;
        }
        for (View& line : part)
            if (indentOf(line) >= level) line.remove_prefix(static_cast<std::size_t>(level));
        recover(parser, part, offset + static_cast<int>(cuts[k]), splits + 1, out);
    }
}

bool docstringLiteral(TSNode node, View text)
{
    const View kind = ts_node_type(node);
    if (kind == "string") {
        const auto source = detail::syntax::sourceOf(node, text);
        const auto quote = source.find_first_of("\"'");
        return quote != View::npos && source.substr(0, quote).find_first_of("fFbB") == View::npos;
    }
    if (kind != "concatenated_string") return false;
    for (std::uint32_t i = 0; i < ts_node_named_child_count(node); ++i) {
        if (!docstringLiteral(ts_node_named_child(node, i), text)) return false;
    }
    return ts_node_named_child_count(node) != 0;
}

/// A module docstring may precede its import run. Use the syntax tree to skip the entire literal, including embedded newlines.
void modulePreamble(const Tree& tree, View text, const std::vector<View>& lines, std::vector<OutlineNode>& targets)
{
    detail::leadingTargets(targets, lines, detail::kPythonLeading);
    if (!tree) return;
    const auto root = ts_tree_root_node(tree.get());
    for (std::uint32_t i = 0; i < ts_node_named_child_count(root); ++i) {
        const auto child = ts_node_named_child(root, i);
        const View kind = ts_node_type(child);
        if (kind == "comment") continue;
        if (kind != "expression_statement" || ts_node_named_child_count(child) != 1) return;
        const auto literal = ts_node_named_child(child, 0);
        if (docstringLiteral(literal, text)) {
            const auto first = lineOf(ts_node_start_point(child));
            const auto last = lineOf(ts_node_end_point(child));
            targets.push_back({"boilerplate", "#docstring", "#docstring", first, last, first, 0, 0,
                               scan::signatureOf(lines[static_cast<std::size_t>(first - 1)]), {}});
            detail::leadingTargets(targets, lines, detail::kPythonLeading, static_cast<std::size_t>(last));
        }
        return;
    }
}

/// The names a module assigns at its top level, which a folded view lists.
void moduleNames(const Tree& tree, View text, const std::vector<View>& lines, std::vector<OutlineNode>& targets)
{
    const auto root = ts_tree_root_node(tree.get());
    for (std::uint32_t i = 0; i < ts_node_named_child_count(root); ++i) {
        const auto statement = ts_node_named_child(root, i);
        if (View(ts_node_type(statement)) != "expression_statement" || ts_node_named_child_count(statement) != 1) continue;
        const auto assignment = ts_node_named_child(statement, 0);
        if (View(ts_node_type(assignment)) != "assignment") continue;
        const auto left = ts_node_named_child(assignment, 0);
        if (View(ts_node_type(left)) != "identifier") continue;
        const std::string name(text.substr(ts_node_start_byte(left), ts_node_end_byte(left) - ts_node_start_byte(left)));
        const auto first = lineOf(ts_node_start_point(statement));
        const auto last = lineOf(ts_node_end_point(statement));
        targets.push_back({.kind = "declaration", .name = name, .qualifiedName = name, .first = first, .last = last, .nameLine = first,
                           .signature = scan::signatureOf(lines[static_cast<std::size_t>(first - 1)]), .children = {}, .separator = "."});
    }
}

void projectPython(TSParser* parser, const Tree& tree, std::string_view text, OutlineDetail detail, Outline& out)
{
    out.partial = damaged(tree);
    std::vector<Declaration> found;
    const auto lines = scan::splitViews(text);
    if (!out.partial) collect(tree, text, 0, found);
    else if (text.size() <= kMaxRecovered) recover(parser, lines, 0, 0, found);
    else unreadable(tree, text, 0, found);
    for (Declaration& d : found) {   // the comment lines directly above a definition and its decorators are part of it (R-BLK-6), a region marker is not
        while (d.first > 1 && static_cast<std::size_t>(d.first) <= lines.size()) {
            const auto above = lines[static_cast<std::size_t>(d.first - 2)];
            const auto from = above.find_first_not_of(" \t");
            if (from == above.npos || above[from] != '#') break;
            const auto word = above.substr(from + 1).find_first_not_of(" \t");
            if (word != above.npos && above.substr(from + 1 + word).starts_with("region")) break;
            if (word != above.npos && above.substr(from + 1 + word).starts_with("endregion")) break;
            --d.first;
        }
    }
    std::ranges::stable_sort(found, [](const Declaration& a, const Declaration& b) { return a.first != b.first ? a.first < b.first : a.last > b.last; });

    const bool targets = detail == OutlineDetail::foldTargets;
    std::vector<OutlineNode> extras;
    if (targets) modulePreamble(tree, text, lines, extras);
    if (targets && tree && !out.partial) moduleNames(tree, text, lines, extras);
    std::vector<std::pair<int, std::string>> enclosing;   // (last line, qualified name) of the classes around the current line
    int functionLast = 0;                                 // declarations inside an outermost function belong to its block
    std::vector<std::pair<int, std::string>> inner;       // the same for the declarations nested inside that function
    for (const Declaration& d : found) {
        if (d.first <= functionLast) {
            if (!targets || d.nameLine <= out.nodes.back().nameLine || d.nameLine > functionLast) continue;
            while (!inner.empty() && d.first > inner.back().first) inner.pop_back();
            auto qualified = (inner.empty() ? out.nodes.back().qualifiedName : inner.back().second) + "." + d.name;
            if (d.function)
                extras.push_back({.kind = "declaration", .name = d.name, .qualifiedName = qualified, .first = d.nameLine, .last = d.nameLine,
                                  .nameLine = d.nameLine, .bodyFrom = 0, .bodyTo = 0,
                                  .signature = scan::signatureOf(lines[static_cast<std::size_t>(d.nameLine - 1)]), .children = {}, .separator = "."});
            inner.emplace_back(d.last, std::move(qualified));
            continue;
        }
        while (!enclosing.empty() && d.first > enclosing.back().first) enclosing.pop_back();
        const auto signature = static_cast<std::size_t>(d.nameLine - 1);
        OutlineNode node{.kind = d.function ? "function" : "class", .name = d.name, .qualifiedName = d.name, .first = d.first, .last = d.last,
                         .nameLine = d.nameLine, .bodyFrom = 0, .bodyTo = 0, .signature = signature < lines.size() ? scan::signatureOf(lines[signature]) : std::string(),
                         .children = {}, .separator = "."};
        node.wholeLines = d.wholeLines;
        if (!enclosing.empty()) node.qualifiedName = enclosing.back().second + "." + d.name;
        if (d.function) {
            functionLast = d.last;
            inner.clear();
            node.bodyFrom = std::min(d.bodyFrom, d.last);
            node.bodyTo = d.last;
            out.nodes.push_back(std::move(node));
        } else {
            enclosing.emplace_back(d.last, node.qualifiedName);
            if (targets) extras.push_back(std::move(node));
        }
    }
    std::ranges::stable_sort(extras, detail::outlineNodeOrder);
    if (targets && detail::mergeOutlineTargets(out, std::move(extras))) out.partial = true;
}

}  // namespace

const OutlineProvider& detail::treeSitterPythonProvider()
{
    static const syntax::Provider provider({"treesitter-python@4", tree_sitter_python, projectPython, false, {syntax::kinds::kFunction, syntax::kinds::kClass}});
    return provider;
}

}  // namespace sub0canvas
