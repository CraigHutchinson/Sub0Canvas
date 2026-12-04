#include "cmake_provider.hpp"

#include "outline_targets.hpp"
#include "treesitter_engine.hpp"

#include <cctype>

extern "C" const TSLanguage* tree_sitter_cmake();

namespace sub0canvas {
namespace {

using namespace detail::syntax;

std::string_view literalArgument(TSNode node, std::string_view text)
{
    auto value = sourceOf(node, text);
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        value.remove_prefix(1);
        value.remove_suffix(1);
    }
    constexpr std::string_view chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.+-";
    return value.find_first_not_of(chars) == value.npos ? value : std::string_view{};
}

TSNode namedChild(TSNode parent, std::string_view kind)
{
    for (auto child = ts_node_named_child(parent, 0); !ts_node_is_null(child); child = ts_node_next_named_sibling(child))
        if (kindOf(child) == kind) return child;
    return {};
}

TSNode arguments(TSNode node)
{
    return namedChild(node, "argument_list");
}

std::string commandName(TSNode node, std::string_view text)
{
    auto name = std::string(sourceOf(namedChild(node, "identifier"), text));
    constexpr std::string_view cpm = "cpmaddpackage";
    if (!std::ranges::equal(name, cpm, [](unsigned char value, char lower) { return std::tolower(value) == lower; })) return name;
    const auto args = arguments(node);
    if (ts_node_is_null(args)) return name;
    bool packageNext = false;
    for (auto arg = ts_node_named_child(args, 0); !ts_node_is_null(arg); arg = ts_node_next_named_sibling(arg)) {
        if (kindOf(arg) != "argument") continue;
        const auto literal = literalArgument(arg, text);
        if (packageNext) {
            if (!literal.empty()) name += "(" + std::string(literal) + ")";
            break;
        }
        packageNext = literal == "NAME";
    }
    return name;
}

void projectCMake(TSParser*, const Tree& tree, std::string_view text, OutlineDetail detail, Outline& out)
{
    out.partial = damaged(tree);
    const auto lines = scan::splitViews(text);
    std::vector<OutlineNode> commands;
    walk(tree, [&](TSNode node) {
        const auto type = kindOf(node);
        const bool function = type == "function_def";
        const bool macro = type == "macro_def";
        const bool command = type == "normal_command";
        if (!function && !macro && (!command || detail != OutlineDetail::foldTargets)) return;
        if (ts_node_has_error(node)) return;
        const int first = lineOf(ts_node_start_point(node)), last = lineOf(ts_node_end_point(node));
        if (command && last - first < 2) return;

        std::string name;
        int bodyFrom = first + 1;
        if (command) {
            name = commandName(node, text);
        } else {
            const auto opener = namedChild(node, function ? "function_command" : "macro_command");
            if (ts_node_is_null(opener)) return;
            const auto args = arguments(opener);
            if (ts_node_is_null(args)) return;
            name = literalArgument(namedChild(args, "argument"), text);
            bodyFrom = std::min(last, lineOf(ts_node_end_point(opener)) + 1);
        }
        if (name.empty()) return;
        OutlineNode target{command ? "command" : "function", name, name, first, last, first, bodyFrom, last,
                           scan::collapse(lines[static_cast<std::size_t>(first - 1)]), {}, last};
        auto& nodes = command ? commands : out.nodes;
        if (!nodes.empty() && nodes.back().last >= first) return;
        nodes.push_back(std::move(target));
    });
    if (!commands.empty() && sub0canvas::detail::mergeOutlineTargets(out, std::move(commands))) out.partial = true;
}

}  // namespace

const OutlineProvider& detail::treeSitterCMakeProvider()
{
    static const syntax::Provider provider({"treesitter-cmake@1", tree_sitter_cmake, projectCMake});
    return provider;
}

}  // namespace sub0canvas
