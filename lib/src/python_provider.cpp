#include "python_provider.hpp"

#include "sub0canvas/blocks.hpp"

#include "outline_targets.hpp"
#include "scan.hpp"

#include <tree_sitter/api.h>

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

constexpr std::size_t kMaxRecovered = 256 * 1024;   ///< damaged text past this many bytes is not parsed piece by piece
constexpr int kMaxSplits = 8;     ///< how many indent levels damaged text is cut into
constexpr int kMaxRepairs = 40;   ///< how many lines of one damaged piece are tried; with kMaxSplits this bounds the work to a multiple of the text

/// One `def` or `class` the parser saw. Lines are 1-based in the whole text.
struct Declaration
{
    bool function;
    std::string name;
    int first, nameLine, bodyFrom, last;
};

struct ParserDelete { void operator()(TSParser* p) const { ts_parser_delete(p); } };
struct TreeDelete { void operator()(TSTree* t) const { ts_tree_delete(t); } };
using Parser = std::unique_ptr<TSParser, ParserDelete>;
using Tree = std::unique_ptr<TSTree, TreeDelete>;

Tree parse(const Parser& parser, View text)
{
    return Tree(ts_parser_parse_string(parser.get(), nullptr, text.data(), static_cast<std::uint32_t>(text.size())));
}

bool damaged(const Tree& tree) { return !tree || ts_node_has_error(ts_tree_root_node(tree.get())); }

int lineOf(TSPoint p) { return static_cast<int>(p.row) + 1; }

TSNode field(TSNode node, View name) { return ts_node_child_by_field_name(node, name.data(), static_cast<std::uint32_t>(name.size())); }

struct Cursor
{
    explicit Cursor(const Tree& tree) : at(ts_tree_cursor_new(ts_tree_root_node(tree.get()))) {}
    ~Cursor() { ts_tree_cursor_delete(&at); }
    Cursor(const Cursor&) = delete;
    Cursor& operator=(const Cursor&) = delete;
    TSTreeCursor at;
};

/// The declarations of `tree`, parsed from `text`, shifted down by `offset` lines. Walks with a cursor: nesting depth in the source never becomes stack depth.
void collect(const Tree& tree, View text, int offset, std::vector<Declaration>& out)
{
    if (!tree) return;
    Cursor cursor(tree);
    int decorated = 0;   // the first line of the decorators waiting for their definition (asking a node for its parent walks down from the root each time)
    for (;;) {
        const TSNode node = ts_tree_cursor_current_node(&cursor.at);
        const View type = ts_node_type(node);
        if (type == "decorated_definition") decorated = lineOf(ts_node_start_point(node));
        if (const bool function = type == "function_definition"; function || type == "class_definition") {
            const TSNode name = field(node, "name"), body = field(node, "body");
            if (!ts_node_is_null(name)) {
                const TSPoint end = ts_node_end_point(node);
                const int at = lineOf(ts_node_start_point(node));
                const int last = end.column == 0 && end.row > 0 ? static_cast<int>(end.row) : lineOf(end);
                out.push_back({function, std::string(text.substr(ts_node_start_byte(name), ts_node_end_byte(name) - ts_node_start_byte(name))),
                               (decorated > 0 ? decorated : at) + offset, at + offset, (ts_node_is_null(body) ? at : lineOf(ts_node_start_point(body))) + offset,
                               last + offset});
            }
            decorated = 0;
        }
        if (ts_tree_cursor_goto_first_child(&cursor.at)) continue;
        while (!ts_tree_cursor_goto_next_sibling(&cursor.at))
            if (!ts_tree_cursor_goto_parent(&cursor.at)) return;
    }
}

/// The line (0-based) of the first thing the parser could not read.
int firstErrorLine(const Tree& tree)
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

void recover(const Parser& parser, const std::vector<View>& lines, int offset, int splits, std::vector<Declaration>& out);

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
void recoverHead(const Parser& parser, const std::vector<View>& head, const std::vector<View>& whole, View indent, int offset, std::vector<Declaration>& out)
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
bool repaired(const Parser& parser, std::vector<View> lines, const Tree& tree, int limit, int offset, std::vector<Declaration>& out)
{
    const int error = firstErrorLine(tree);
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
void recover(const Parser& parser, const std::vector<View>& lines, int offset, int splits, std::vector<Declaration>& out)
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

class TreeSitterPythonProvider final : public OutlineProvider
{
public:
    [[nodiscard]] std::string name() const override { return "treesitter-python@1"; }

    [[nodiscard]] Outline outline(std::string_view text) const override { return outline(text, OutlineDetail::blocks); }

    [[nodiscard]] Outline outline(std::string_view text, OutlineDetail detail) const override
    {
        Outline out;
        out.provider = name();
        const Parser parser(ts_parser_new());
        // The grammar is compiled with this runtime, and a text past tree-sitter's 32-bit offsets is not outlined.
        if (!parser || !ts_parser_set_language(parser.get(), tree_sitter_python()) || text.size() >= std::numeric_limits<std::uint32_t>::max() / 2) {
            out.partial = true;
            return out;
        }
        std::vector<Declaration> found;
        const auto lines = scan::splitViews(text);
        const Tree tree = parse(parser, text);
        out.partial = damaged(tree);
        if (!out.partial) collect(tree, text, 0, found);
        else if (text.size() <= kMaxRecovered) recover(parser, lines, 0, 0, found);
        else unreadable(tree, text, 0, found);
        std::ranges::stable_sort(found, [](const Declaration& a, const Declaration& b) { return a.first != b.first ? a.first < b.first : a.last > b.last; });

        const bool targets = detail == OutlineDetail::foldTargets;
        std::vector<OutlineNode> extras;
        if (targets) detail::leadingTargets(extras, lines, true);
        std::vector<std::pair<int, std::string>> enclosing;   // (last line, qualified name) of the classes around the current line
        int functionLast = 0;                                 // declarations inside an outermost function belong to its block
        for (const Declaration& d : found) {
            if (d.first <= functionLast) {
                if (targets && d.function && d.nameLine > out.nodes.back().nameLine && d.nameLine <= functionLast) {
                    const auto signature = static_cast<std::size_t>(d.nameLine - 1);
                    extras.push_back({"declaration", d.name, out.nodes.back().qualifiedName + "." + d.name,
                                      d.nameLine, d.nameLine, d.nameLine, 0, 0, scan::collapse(lines[signature]), {}});
                }
                continue;
            }
            while (!enclosing.empty() && d.first > enclosing.back().first) enclosing.pop_back();
            const auto signature = static_cast<std::size_t>(d.nameLine - 1);
            OutlineNode node{.kind = d.function ? "function" : "class", .name = d.name, .qualifiedName = d.name, .first = d.first, .last = d.last,
                             .nameLine = d.nameLine, .bodyFrom = 0, .bodyTo = 0, .signature = signature < lines.size() ? scan::collapse(lines[signature]) : std::string(),
                             .children = {}};
            if (d.function) {
                functionLast = d.last;
                node.bodyFrom = std::min(d.bodyFrom, d.last);
                node.bodyTo = d.last;
                out.nodes.push_back(std::move(node));
            } else {
                if (!enclosing.empty()) node.qualifiedName = enclosing.back().second + "." + d.name;
                enclosing.emplace_back(d.last, node.qualifiedName);
                if (targets) extras.push_back(std::move(node));
            }
        }
        if (targets && detail::mergeOutlineTargets(out, std::move(extras))) out.partial = true;
        return out;
    }
};

}  // namespace

const OutlineProvider& detail::treeSitterPythonProvider()
{
    static const TreeSitterPythonProvider provider;
    return provider;
}

}  // namespace sub0canvas
