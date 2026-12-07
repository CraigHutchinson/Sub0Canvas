// Shell scripts, Bash and PowerShell (docs/BLOCK_DISCOVERY.md 4.10): functions and class methods are identity blocks; classes and multi-line control
// blocks are only things to fold. A control block opens no scope, as in CMake.
#include "outline_targets.hpp"
#include "treesitter_engine.hpp"

#include <algorithm>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

extern "C" const TSLanguage* tree_sitter_bash();
extern "C" const TSLanguage* tree_sitter_powershell();

namespace sub0canvas {
namespace {

using namespace detail::syntax;

/// A control block is worth a fold line only when it hides something between its opening and closing lines.
constexpr int kControlLines = 3;

bool oneOf(std::string_view kind, std::initializer_list<std::string_view> kinds) { return std::ranges::find(kinds, kind) != kinds.end(); }

/// Blocks and fold targets as a walk finds them, merged at the end.
struct Found
{
    Found(std::string_view text, OutlineDetail detail, Outline& out)
        : lines(scan::splitViews(text)), targets(detail == OutlineDetail::foldTargets), out(out)
    {
        if (targets) detail::leadingTargets(extras, lines, {"#", false, {}, "", ""});
    }

    /// A node of `kind` over `node`'s lines; `body` is its braced or parenthesised body, null when it has none.
    OutlineNode make(std::string_view kind, std::string name, std::string qualified, TSNode node, TSNode body, int nameLine, std::string_view separator) const
    {
        const int first = std::min(lineOf(ts_node_start_point(node)), nameLine);
        const int last = endLine(node, lines.size());
        const int closer = ts_node_is_null(body) ? 0 : endLine(body, lines.size());
        const int bodyFrom = closer ? std::min(lineOf(ts_node_start_point(body)) + 1, closer) : 0;
        return {.kind = std::string(kind), .name = std::move(name), .qualifiedName = std::move(qualified), .first = first, .last = last,
                .nameLine = nameLine, .bodyFrom = bodyFrom, .bodyTo = bodyFrom ? closer : 0,
                .signature = scan::collapse(lines[static_cast<std::size_t>(nameLine - 1)]), .children = {}, .closer = closer, .separator = separator};
    }

    void control(TSNode node)
    {
        const int first = lineOf(ts_node_start_point(node)), last = endLine(node, lines.size());
        if (!targets || last - first + 1 < kControlLines) return;
        const auto name = scan::collapse(lines[static_cast<std::size_t>(first - 1)]);
        extras.push_back({.kind = "control", .name = name, .qualifiedName = name, .first = first, .last = last, .nameLine = first,
                          .bodyFrom = first + 1, .bodyTo = last, .signature = name, .children = {}, .closer = last, .separator = ""});
    }

    void finish()
    {
        const auto order = [](const OutlineNode& a, const OutlineNode& b) { return a.first != b.first ? a.first < b.first : a.last > b.last; };
        std::ranges::stable_sort(out.nodes, order);
        std::ranges::stable_sort(extras, order);
        detail::keepBlocksWhole(extras, out.nodes);
        if (detail::mergeOutlineTargets(out, std::move(extras))) out.partial = true;
    }

    const std::vector<std::string_view> lines;
    const bool targets;
    Outline& out;
    std::vector<OutlineNode> extras;
};

void projectBash(TSParser*, const Tree& tree, std::string_view text, OutlineDetail detail, Outline& out)
{
    out.partial = damaged(tree);
    Found found(text, detail, out);
    walk(tree, [&](TSNode node) {
        if (!ts_node_is_named(node)) return;
        const auto kind = kindOf(node);
        if (oneOf(kind, {"if_statement", "for_statement", "c_style_for_statement", "while_statement", "case_statement"})) return found.control(node);
        if (kind != "function_definition") return;
        const auto at = field(node, "name");
        const std::string name(sourceOf(at, text));
        if (name.empty() || ts_node_has_error(at)) return;
        out.nodes.push_back(found.make("function", name, name, node, field(node, "body"), lineOf(ts_node_start_point(at)), ""));
    });
    found.finish();
}

void projectPowerShell(TSParser*, const Tree& tree, std::string_view text, OutlineDetail detail, Outline& out)
{
    out.partial = damaged(tree);
    Found found(text, detail, out);
    std::string className;
    std::uint32_t classEnd = 0;
    walk(tree, [&](TSNode node) {
        if (!ts_node_is_named(node)) return;
        const auto kind = kindOf(node);
        if (oneOf(kind, {"if_statement", "foreach_statement", "for_statement", "while_statement", "do_statement", "switch_statement", "try_statement"}))
            return found.control(node);
        const bool function = kind == "function_statement", method = kind == "class_method_definition", type = kind == "class_statement";
        if (!function && !method && !type) return;
        const auto at = namedChild(node, function ? "function_name" : "simple_name");
        const std::string name(sourceOf(at, text));
        if (name.empty() || ts_node_has_error(at)) return;
        if (ts_node_start_byte(node) >= classEnd) className.clear();
        if (type) {
            className = name;
            classEnd = ts_node_end_byte(node);
        }
        // The grammar has no body node: a definition that ends with `}` is its own body.
        const auto body = sourceOf(node, text).ends_with('}') ? node : TSNode{};
        const int nameLine = lineOf(ts_node_start_point(at));
        if (type) {
            if (found.targets) found.extras.push_back(found.make("class", name, name, node, body, nameLine, "."));
            return;
        }
        const std::string qualified = method && !className.empty() ? className + "." + name : name;
        out.nodes.push_back(found.make(method ? "method" : "function", name, qualified, node, body, nameLine, "."));
    });
    found.finish();
}

}  // namespace

const OutlineProvider& detail::treeSitterBashProvider()
{
    static const syntax::Provider provider({"treesitter-bash@1", tree_sitter_bash, projectBash});
    return provider;
}

const OutlineProvider& detail::treeSitterPowerShellProvider()
{
    static const syntax::Provider provider({"treesitter-powershell@1", tree_sitter_powershell, projectPowerShell});
    return provider;
}

}  // namespace sub0canvas
