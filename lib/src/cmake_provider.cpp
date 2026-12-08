#include "sub0canvas/cmake_syntax.hpp"

#include "outline_targets.hpp"
#include "treesitter_engine.hpp"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <utility>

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

TSNode arguments(TSNode node)
{
    return namedChild(node, "argument_list");
}

/// Commands whose first argument is what they declare, so `add_library(core)` names the block.
constexpr std::string_view kNamedByFirstArgument[] = {"add_library", "add_executable", "add_custom_target", "add_test"};

/// CMake commands are spelled in any case.
bool sameCommand(std::string_view name, std::string_view lower)
{
    return std::ranges::equal(name, lower, [](unsigned char value, char want) { return std::tolower(value) == want; });
}

/// The blocks CMake's own control flow makes, and the command that opens each (the nodes of the grammar's `queries/folds.scm` beside definitions).
constexpr std::pair<std::string_view, std::string_view> kControlBlocks[] = {
    {"if_condition", "if_command"}, {"foreach_loop", "foreach_command"}, {"while_loop", "while_command"}, {"block_def", "block_command"}};

bool cpmCall(std::string_view name) { return sameCommand(name, "cpmaddpackage"); }

struct CpmArguments { std::string_view name, ref; };

CpmArguments cpmArguments(TSNode node, std::string_view text)
{
    CpmArguments result;
    const auto args = arguments(node);
    if (ts_node_is_null(args)) return result;
    std::string_view option;
    for (auto arg = ts_node_named_child(args, 0); !ts_node_is_null(arg); arg = ts_node_next_named_sibling(arg)) {
        if (kindOf(arg) != "argument") continue;
        const auto literal = literalArgument(arg, text);
        if (option == "NAME") {
            result.name = literal;
            option = {};
            continue;
        }
        if (option == "GIT_TAG") {
            auto ref = sourceOf(arg, text);
            if (ref.size() >= 2 && ref.starts_with('"') && ref.ends_with('"')) {
                ref.remove_prefix(1);
                ref.remove_suffix(1);
            }
            if (!ref.empty() && ref.find_first_of("$; \t\r\n\\") == ref.npos) result.ref = ref;
            option = {};
            continue;
        }
        option = literal;
    }
    return result;
}

std::string commandName(TSNode node, std::string_view text)
{
    auto name = std::string(sourceOf(namedChild(node, "identifier"), text));
    if (cpmCall(name)) {
        const auto package = cpmArguments(node, text).name;
        if (!package.empty()) name += "(" + std::string(package) + ")";
    }
    for (const std::string_view command : kNamedByFirstArgument) {
        if (!sameCommand(name, command)) continue;
        const auto args = arguments(node);
        auto arg = ts_node_is_null(args) ? TSNode{} : namedChild(args, "argument");
        if (!ts_node_is_null(arg) && sourceOf(arg, text) == "NAME") arg = ts_node_next_named_sibling(arg);   // add_test(NAME x ...)
        const auto target = ts_node_is_null(arg) ? std::string_view{} : literalArgument(arg, text);
        if (!target.empty()) name += "(" + std::string(target) + ")";
    }
    return name;
}

void projectCMake(TSParser*, const Tree& tree, std::string_view text, OutlineDetail detail, Outline& out)
{
    out.partial = damaged(tree);
    const auto lines = scan::splitViews(text);
    std::vector<OutlineNode> commands, controls;
    walk(tree, [&](TSNode node) {
        const auto type = kindOf(node);
        const bool function = type == "function_def";
        const bool macro = type == "macro_def";
        const bool command = type == "normal_command";
        const auto control = std::ranges::find(kControlBlocks, type, &std::pair<std::string_view, std::string_view>::first);
        if (control != std::end(kControlBlocks)) {
            // A view target, never an identity block. Damage inside it leaves its own opener and end readable.
            const auto opener = namedChild(node, control->second);
            const int first = lineOf(ts_node_start_point(node)), last = lineOf(ts_node_end_point(node));
            if (detail != OutlineDetail::foldTargets || ts_node_is_null(opener) || last - first < 2) return;
            const auto name = scan::collapse(sourceOf(opener, text));
            controls.push_back({"control", name, name, first, last, first, std::min(last, lineOf(ts_node_end_point(opener)) + 1), last, name, {}, last, ""});
            return;
        }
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
                           scan::signatureOf(lines[static_cast<std::size_t>(first - 1)]), {}, last, ""};
        auto& nodes = command ? commands : out.nodes;
        if (!nodes.empty() && nodes.back().last >= first) return;
        nodes.push_back(std::move(target));
    });
    commands.insert(commands.end(), std::make_move_iterator(controls.begin()), std::make_move_iterator(controls.end()));
    std::ranges::stable_sort(commands, [](const OutlineNode& a, const OutlineNode& b) { return a.first != b.first ? a.first < b.first : a.last > b.last; });
    if (!commands.empty() && sub0canvas::detail::mergeOutlineTargets(out, std::move(commands))) out.partial = true;
}

}  // namespace

std::vector<CpmDeclaration> cmakeCpmDeclarations(std::string_view text)
{
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    const auto lease = detail::syntax::parserFor(tree_sitter_cmake());
    TSParser* parser = lease.get();
    if (!parser || !detail::syntax::fitsOffsets(text)) return {};
    const auto tree = detail::syntax::parse(parser, text);
    std::vector<CpmDeclaration> declarations;
    detail::syntax::walk(tree, [&](TSNode node) {
        if (kindOf(node) != "normal_command" || ts_node_has_error(node) ||
            !cpmCall(sourceOf(namedChild(node, "identifier"), text))) return;
        const auto args = cpmArguments(node, text);
        declarations.push_back({std::string(args.name), std::string(args.ref), lineOf(ts_node_start_point(node)), lineOf(ts_node_end_point(node))});
    });
    return declarations;
}

const OutlineProvider& detail::treeSitterCMakeProvider()
{
    static const syntax::Provider provider({"treesitter-cmake@3", tree_sitter_cmake, projectCMake, false, {syntax::kinds::kFunction, {}}});
    return provider;
}

}  // namespace sub0canvas
