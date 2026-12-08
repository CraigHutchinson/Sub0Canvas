// Shell scripts, Bash and PowerShell (docs/clean/block-discovery/spec.md S33): functions and class methods are identity blocks; classes and multi-line control
// blocks are only things to fold. A control block opens no scope, as in CMake.
#include "outline_targets.hpp"
#include "treesitter_engine.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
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

    /// A node of `kind` over `node`'s lines. Its body opens on line `open` and closes on line `closer`; both are zero when it has none.
    OutlineNode make(std::string_view kind, std::string name, std::string qualified, TSNode node, int open, int closer, int nameLine,
                     std::string_view separator) const
    {
        const int first = std::min(lineOf(ts_node_start_point(node)), nameLine);
        const int last = endLine(node, lines.size());
        const int bodyFrom = open && closer ? std::min(open + 1, closer) : 0;
        return {.kind = std::string(kind), .name = std::move(name), .qualifiedName = std::move(qualified), .first = first, .last = last,
                .nameLine = nameLine, .bodyFrom = bodyFrom, .bodyTo = bodyFrom ? closer : 0,
                .signature = scan::signatureOf(lines[static_cast<std::size_t>(nameLine - 1)]), .children = {}, .closer = closer, .separator = separator};
    }

    void control(TSNode node)
    {
        const int first = lineOf(ts_node_start_point(node)), last = endLine(node, lines.size());
        if (!targets || last - first + 1 < kControlLines) return;
        const auto name = scan::signatureOf(lines[static_cast<std::size_t>(first - 1)]);
        extras.push_back({.kind = "control", .name = name, .qualifiedName = name, .first = first, .last = last, .nameLine = first,
                          .bodyFrom = first + 1, .bodyTo = last, .signature = name, .children = {}, .closer = last, .separator = ""});
    }

    void finish()
    {
        const auto order = [](const OutlineNode& a, const OutlineNode& b) { return a.first != b.first ? a.first < b.first : a.last > b.last; };
        detail::keepFirstOfSharedLines(out.nodes);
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

/// A PowerShell name without a scope modifier: `function global:Get-Thing` defines `Get-Thing`.
std::string unscoped(std::string_view name)
{
    const auto colon = name.find(':');
    if (colon != std::string_view::npos) {
        std::string scope(name.substr(0, colon));
        for (char& c : scope) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (oneOf(scope, {"global", "script", "local", "private"})) name.remove_prefix(colon + 1);
    }
    return std::string(name);
}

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
        const auto body = field(node, "body");
        const bool closed = !ts_node_is_null(body);
        out.nodes.push_back(found.make("function", name, name, node, closed ? lineOf(ts_node_start_point(body)) : 0,
                                       closed ? endLine(body, found.lines.size()) : 0, lineOf(ts_node_start_point(at)), ""));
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
        const auto name = unscoped(sourceOf(at, text));
        if (name.empty() || ts_node_has_error(at)) return;
        if (ts_node_start_byte(node) >= classEnd) className.clear();
        if (type) {
            className = name;
            classEnd = ts_node_end_byte(node);
        }
        // The grammar has no body node: the body runs from the definition's `{` to the `}` that ends it.
        int open = 0;
        for (std::uint32_t i = 0; i < ts_node_child_count(node) && !open; ++i)
            if (kindOf(ts_node_child(node, i)) == "{") open = lineOf(ts_node_start_point(ts_node_child(node, i)));
        const int closer = open && sourceOf(node, text).ends_with('}') ? endLine(node, found.lines.size()) : 0;
        const int nameLine = lineOf(ts_node_start_point(at));
        if (type) {
            if (found.targets) found.extras.push_back(found.make("class", name, name, node, open, closer, nameLine, "."));
            return;
        }
        const std::string qualified = method && !className.empty() ? className + "." + name : name;
        out.nodes.push_back(found.make(method ? "method" : "function", name, qualified, node, open, closer, nameLine, "."));
    });
    found.finish();
}

}  // namespace

const OutlineProvider& detail::treeSitterBashProvider()
{
    static const syntax::Provider provider({"treesitter-bash@1", tree_sitter_bash, projectBash, false, {syntax::kinds::kFunction, {}}});
    return provider;
}

const OutlineProvider& detail::treeSitterPowerShellProvider()
{
    static const syntax::Provider provider({"treesitter-powershell@1", tree_sitter_powershell, projectPowerShell, false, {syntax::kinds::kCallable, syntax::kinds::kClass}});
    return provider;
}

}  // namespace sub0canvas
