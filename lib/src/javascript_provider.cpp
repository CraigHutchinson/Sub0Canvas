#include "outline_targets.hpp"
#include "treesitter_engine.hpp"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

extern "C" const TSLanguage* tree_sitter_javascript();
extern "C" const TSLanguage* tree_sitter_typescript();
extern "C" const TSLanguage* tree_sitter_tsx();

namespace sub0canvas {
namespace {

using namespace detail::syntax;

constexpr detail::LeadingSyntax kJavaScriptLeading{"//", true, {"import ", {}}, "#imports", "", false, true};

bool functionValue(std::string_view kind)
{
    return kind == "arrow_function" || kind == "function_expression" || kind == "generator_function";
}

/// A type or namespace that only TypeScript writes; "" for any other node.
std::string_view typeScriptType(std::string_view node)
{
    if (node == "abstract_class_declaration") return "class";
    if (node == "interface_declaration") return "interface";
    if (node == "enum_declaration") return "enum";
    if (node == "internal_module" || node == "module") return "namespace";
    return {};
}

/// A member or signature with no body of its own, which TypeScript writes in types and ambient blocks.
bool typeScriptDeclaration(std::string_view node)
{
    return node == "method_signature" || node == "abstract_method_signature" || node == "function_signature" || node == "property_signature" ||
           node == "type_alias_declaration" || node == "public_field_definition";
}

std::string_view unquoted(std::string_view text)
{
    if (text.size() >= 2 && (text.front() == '"' || text.front() == '\'' || text.front() == '`') && text.back() == text.front())
        return text.substr(1, text.size() - 2);
    return text;
}

/// What a function or class is called where it is written: its own name, else the variable, property or field that holds it. A callback of a call
/// that opens with a string, such as `test("adds", () => {})`, is named by that call. Empty for any other anonymous value.
struct Name
{
    TSNode at{};
    std::string leaf, path;   ///< `path` is the leaf, or the dotted target it was assigned to
};

Name nameOf(TSNode node, std::string_view text)
{
    const auto kind = kindOf(node);
    const auto named = [&](TSNode at) {
        std::string leaf(unquoted(sourceOf(at, text)));
        return Name{at, leaf, leaf};
    };
    if (kind == "function_declaration" || kind == "generator_function_declaration" || kind == "class_declaration" || kind == "method_definition" ||
        !typeScriptType(kind).empty() || typeScriptDeclaration(kind))
        return named(field(node, "name"));
    const auto owner = ts_node_parent(node);
    const auto holds = kindOf(owner);
    if (holds == "variable_declarator") return named(field(owner, "name"));
    if (holds == "pair") return named(field(owner, "key"));
    if (holds == "field_definition") return named(field(owner, "property"));
    if (holds == "public_field_definition") return named(field(owner, "name"));
    if (holds == "assignment_expression") {
        const auto left = field(owner, "left");
        if (kindOf(left) == "identifier") return named(left);
        if (kindOf(left) == "member_expression") {
            const auto property = field(left, "property");
            return {property, std::string(sourceOf(property, text)), std::string(sourceOf(left, text))};
        }
    }
    const auto own = field(node, "name");
    if (!ts_node_is_null(own)) return named(own);
    if (holds == "arguments") {
        const auto call = ts_node_parent(owner);
        const auto first = ts_node_named_child(owner, 0);
        if (kindOf(call) == "call_expression" && (kindOf(first) == "string" || kindOf(first) == "template_string")) {
            const auto label = std::string(sourceOf(field(call, "function"), text)) + "(" + std::string(unquoted(sourceOf(first, text))) + ")";
            return {first, label, label};
        }
    }
    return {};
}

/// The names of the classes, functions and named objects around a node, outermost first.
std::string scopesOf(TSNode node, std::string_view text)
{
    std::vector<std::string> scopes;
    for (auto parent = ts_node_parent(node); !ts_node_is_null(parent); parent = ts_node_parent(parent)) {
        const auto kind = kindOf(parent);
        const bool callable = functionValue(kind) || kind == "function_declaration" || kind == "generator_function_declaration" || kind == "method_definition";
        const bool type = kind == "class_declaration" || kind == "class" || !typeScriptType(kind).empty();
        const auto holder = kind == "object" ? kindOf(ts_node_parent(parent)) : std::string_view{};
        const bool object = holder == "variable_declarator" || holder == "pair";   // `a = { b: { c() {} } }` is `a.b.c`
        if (!callable && !type && !object) continue;
        auto name = holder == "pair" ? std::string(sourceOf(field(ts_node_parent(parent), "key"), text)) : nameOf(parent, text).path;
        if (!name.empty()) scopes.push_back(std::move(name));
    }
    std::string out;
    for (auto it = scopes.rbegin(); it != scopes.rend(); ++it) {
        out += *it;
        out += '.';
    }
    return out;
}

/// The statement that introduces a value, so `export const run = () => {}` spans from `export`.
TSNode statementOf(TSNode node)
{
    for (;;) {
        const auto parent = ts_node_parent(node);
        const auto kind = kindOf(parent);
        const bool wraps = kind == "variable_declarator" || kind == "lexical_declaration" || kind == "variable_declaration" ||
                           kind == "export_statement" || kind == "assignment_expression" || kind == "expression_statement" || kind == "pair" ||
                           kind == "field_definition" || kind == "public_field_definition" || kind == "ambient_declaration";
        // One `const` holding several values is none of theirs.
        const bool shared = (kind == "lexical_declaration" || kind == "variable_declaration") && ts_node_named_child_count(parent) > 1;
        if (!wraps || shared || ts_node_start_point(parent).row != ts_node_start_point(node).row) return node;
        node = parent;
    }
}

void projectJavaScript(TSParser*, const Tree& tree, std::string_view text, OutlineDetail detail, Outline& out)
{
    out.partial = damaged(tree);
    const auto lines = scan::splitViews(text);
    const bool targets = detail == OutlineDetail::foldTargets;
    std::vector<OutlineNode> extras;   // a block wins over a fold target of the same lines, so a class field that holds a function stays a block
    if (targets) detail::leadingTargets(extras, lines, kJavaScriptLeading);
    walk(tree, [&](TSNode node) {
        const auto kind = kindOf(node);
        const bool method = kind == "method_definition";
        const bool function = method || kind == "function_declaration" || kind == "generator_function_declaration" || functionValue(kind);
        const auto typed = typeScriptType(kind);
        const bool type = targets && (kind == "class_declaration" || kind == "class" || !typed.empty());
        // A top-level value that is no function or import is named too, so a folded view lists it.
        const auto scope = kind == "variable_declarator" ? kindOf(ts_node_parent(ts_node_parent(node))) : std::string_view{};
        const bool constant = targets && kind == "variable_declarator" && (scope == "program" || scope == "export_statement") &&
                              kindOf(field(node, "name")) == "identifier" && !functionValue(kindOf(field(node, "value"))) &&
                              !sourceOf(field(node, "value"), text).starts_with("require(");
        const bool declaration = (targets && typeScriptDeclaration(kind)) || constant;
        if (!function && !type && !declaration) return;
        if (!ts_node_is_named(node)) return;   // the `class` keyword shares its expression's kind
        const auto own = constant ? field(node, "name") : TSNode{};
        const auto name = constant ? Name{own, std::string(sourceOf(own, text)), std::string(sourceOf(own, text))} : nameOf(node, text);
        if (name.leaf.empty()) return;
        const auto body = field(node, "body");
        const auto of = kindOf(body);
        const bool braced = of == "statement_block" || of == "class_body" || of == "interface_body" || of == "enum_body";
        const auto whole = statementOf(node);   // a declarator's is its `const` statement
        auto decorated = whole;   // TypeScript writes a method's decorators before it, in the class body
        while (kindOf(ts_node_prev_named_sibling(decorated)) == "decorator") decorated = ts_node_prev_named_sibling(decorated);
        const int last = endLine(whole, lines.size());
        const int nameLine = lineOf(ts_node_start_point(name.at));
        const int first = std::min(withDocComments(decorated, lineOf(ts_node_start_point(decorated)), lines), nameLine);   // damage can leave a value on a later line than its name
        const int closer = braced ? endLine(body, lines.size()) : 0;
        const int bodyFrom = function && braced ? std::min(lineOf(ts_node_start_point(body)) + 1, closer) : 0;
        const std::string_view outline = type ? (typed.empty() ? "class" : typed) : declaration ? "declaration" : method ? "method" : "function";
        // The statement must start and end its lines apart from whitespace, so a line-based edit cannot clip a neighbour on the same line.
        const auto begin = ts_node_start_point(decorated), end = ts_node_end_point(whole);
        const bool wholeLines = function && !ts_node_has_error(whole) && last == lineOf(end) &&
            begin.row < lines.size() && end.row < lines.size() &&
            lines[begin.row].substr(0, begin.column).find_first_not_of(" \t") == std::string_view::npos &&
            lines[end.row].substr(end.column).find_first_not_of(" \t\r") == std::string_view::npos;
        (function ? out.nodes : extras).push_back({.kind = std::string(outline), .name = name.leaf,
                         .qualifiedName = scopesOf(node, text) + name.path, .first = first, .last = last, .nameLine = nameLine,
                         .bodyFrom = bodyFrom, .bodyTo = bodyFrom ? closer : 0,
                         .signature = scan::signatureOf(lines[static_cast<std::size_t>(nameLine - 1)]), .children = {}, .closer = closer, .separator = ".", .wholeLines = wholeLines});
    });
    const auto order = [](const OutlineNode& a, const OutlineNode& b) { return a.first != b.first ? a.first < b.first : a.last > b.last; };
    detail::keepFirstOfSharedLines(out.nodes);
    std::ranges::stable_sort(out.nodes, order);
    std::ranges::stable_sort(extras, order);
    detail::keepBlocksWhole(extras, out.nodes);
    if (detail::mergeOutlineTargets(out, std::move(extras))) out.partial = true;
}

}  // namespace

const OutlineProvider& detail::treeSitterJavaScriptProvider()
{
    static const syntax::Provider provider({"treesitter-javascript@2", tree_sitter_javascript, projectJavaScript, false, {syntax::kinds::kCallable, syntax::kinds::kContainers}});
    return provider;
}

const OutlineProvider& detail::treeSitterTypeScriptProvider()
{
    static const syntax::Provider provider({"treesitter-typescript@1", tree_sitter_typescript, projectJavaScript, false, {syntax::kinds::kCallable, syntax::kinds::kContainers}});
    return provider;
}

const OutlineProvider& detail::treeSitterTsxProvider()
{
    static const syntax::Provider provider({"treesitter-tsx@1", tree_sitter_tsx, projectJavaScript, false, {syntax::kinds::kCallable, syntax::kinds::kContainers}});
    return provider;
}

}  // namespace sub0canvas
