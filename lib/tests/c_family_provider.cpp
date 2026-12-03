#include "c_family_provider.hpp"

#include "outline_targets.hpp"
#include "treesitter_engine.hpp"

extern "C" const TSLanguage* tree_sitter_c();
extern "C" const TSLanguage* tree_sitter_cpp();

namespace sub0canvas {
namespace {

using namespace detail::syntax;

std::string_view kindOf(TSNode node)
{
    if (ts_node_is_null(node)) return {};
    return ts_node_type(node);
}

std::string_view sourceOf(TSNode node, std::string_view text)
{
    if (ts_node_is_null(node)) return {};
    const auto first = ts_node_start_byte(node);
    return text.substr(first, ts_node_end_byte(node) - first);
}

/// Follow the declarator chain so function-pointer parameters cannot become the function's name.
TSNode declaredName(TSNode node)
{
    while (!ts_node_is_null(node)) {
        const auto kind = kindOf(node);
        if (kind == "identifier" || kind == "field_identifier" || kind == "qualified_identifier" ||
            kind == "destructor_name" || kind == "operator_name" || kind == "operator_cast" || kind == "template_function" ||
            kind == "template_method")
            return node;
        auto next = field(node, "declarator");
        if (ts_node_is_null(next) && (kind == "parenthesized_declarator" || kind == "reference_declarator"))
            next = ts_node_named_child(node, 0);
        node = next;
    }
    return {};
}

std::string_view scopeKind(std::string_view kind)
{
    if (kind == "namespace_definition") return "namespace";
    if (kind == "class_specifier") return "class";
    if (kind == "struct_specifier") return "struct";
    if (kind == "union_specifier") return "union";
    if (kind == "enum_specifier") return "enum";
    return {};
}

std::string qualifiedName(TSNode node, std::string_view name, std::string_view text)
{
    if (name.starts_with("::")) return std::string(name.substr(2));
    std::vector<std::string_view> scopes;
    for (auto parent = ts_node_parent(node); !ts_node_is_null(parent); parent = ts_node_parent(parent)) {
        if (scopeKind(kindOf(parent)).empty()) continue;
        const auto scope = sourceOf(field(parent, "name"), text);
        if (!scope.empty()) scopes.push_back(scope);
    }

    std::string qualified;
    for (auto it = scopes.rbegin(); it != scopes.rend(); ++it) {
        qualified += *it;
        qualified += "::";
    }
    qualified += name;
    return qualified;
}

bool properCloser(TSNode body)
{
    if (ts_node_is_null(body)) return false;
    const auto count = ts_node_child_count(body);
    if (count == 0) return false;
    const auto closer = ts_node_child(body, count - 1);
    return kindOf(closer) == "}" && !ts_node_is_missing(closer);
}

/// Keep access sections within their own field list or conditional branch.
int accessEnd(TSNode node)
{
    auto sibling = ts_node_next_sibling(node);
    for (; !ts_node_is_null(sibling); sibling = ts_node_next_sibling(sibling)) {
        const auto kind = kindOf(sibling);
        if (kind == "access_specifier" || kind == "}" || kind == "#endif" || kind == "preproc_else" || kind == "preproc_elif")
            return lineOf(ts_node_start_point(sibling)) - 1;
    }
    return lineOf(ts_node_end_point(ts_node_parent(node)));
}

/// The C++ grammar models a parameter's braced default as a compound literal with a missing type.
bool bracedDefaultPlaceholder(TSNode missing)
{
    if (kindOf(missing) != "type_identifier") return false;
    const auto literal = ts_node_parent(missing);
    if (kindOf(literal) != "compound_literal_expression" || !ts_node_eq(field(literal, "type"), missing)) return false;
    const auto parameter = ts_node_parent(literal);
    return kindOf(parameter) == "optional_parameter_declaration" && ts_node_eq(field(parameter, "default_value"), literal)
           && properCloser(field(literal, "value"));
}

bool unnamedBitfield(TSNode missing)
{
    if (kindOf(missing) != "field_identifier") return false;
    const auto declaration = ts_node_parent(missing);
    const auto width = ts_node_next_named_sibling(missing);
    return kindOf(declaration) == "field_declaration" && ts_node_eq(field(declaration, "declarator"), missing)
           && kindOf(width) == "bitfield_clause" && !ts_node_has_error(width);
}

bool unnamedMemberPointer(TSNode missing)
{
    if (kindOf(missing) != "type_identifier") return false;
    const auto pointer = ts_node_parent(missing);
    if (kindOf(pointer) != "pointer_type_declarator" || !ts_node_eq(field(pointer, "declarator"), missing)) return false;
    const auto qualified = ts_node_parent(pointer);
    const auto parameter = ts_node_parent(qualified);
    return kindOf(qualified) == "qualified_identifier" && kindOf(parameter) == "parameter_declaration"
           && ts_node_eq(field(qualified, "name"), pointer) && ts_node_eq(field(parameter, "declarator"), qualified);
}

bool operatorCallPlaceholder(TSNode missing, std::string_view text)
{
    if (kindOf(missing) != "::") return false;
    const auto qualified = ts_node_parent(missing);
    const auto call = ts_node_parent(qualified);
    if (kindOf(qualified) != "qualified_identifier" || kindOf(call) != "call_expression" ||
        !ts_node_eq(field(call, "function"), qualified) || sourceOf(field(qualified, "scope"), text) != "operator")
        return false;
    const auto name = sourceOf(field(qualified, "name"), text);
    return name == "new" || name == "delete";
}

bool syntheticPlaceholder(TSNode missing, std::string_view text)
{
    return bracedDefaultPlaceholder(missing) || unnamedBitfield(missing) || unnamedMemberPointer(missing)
           || operatorCallPlaceholder(missing, text);
}

/// Recovery may mistake an orphaned constructor initializer for a definition.
bool initializerFragment(TSNode function, std::string_view text)
{
    const auto prefix = ts_node_prev_named_sibling(function);
    if (kindOf(prefix) != "ERROR" || ts_node_end_point(prefix).row != ts_node_start_point(function).row) return false;
    const auto token = sourceOf(prefix, text);
    return token == ":" || token == ",";
}

void projectC(TSParser*, const Tree& tree, std::string_view text, OutlineDetail detail, Outline& out)
{
    const bool parseHasErrors = damaged(tree);
    const auto lines = scan::splitViews(text);
    const bool targets = detail == OutlineDetail::foldTargets;
    std::vector<OutlineNode> extras;
    if (targets) sub0canvas::detail::leadingTargets(extras, lines, false);

    std::vector<OutlineNode*> functions;
    walk(tree, [&](TSNode node) {
        if (parseHasErrors && !out.partial)
            out.partial = ts_node_is_error(node) || (ts_node_is_missing(node) && !syntheticPlaceholder(node, text));
        const auto syntaxKind = kindOf(node);
        const bool declaration = syntaxKind == "declaration" || syntaxKind == "field_declaration";
        const auto declarator = declaration || syntaxKind == "function_definition" ? field(node, "declarator") : TSNode{};
        const auto initializer = kindOf(declarator) == "init_declarator" ? field(declarator, "value") : TSNode{};
        // Preserve the identities the brace provider gives assigned lambdas.
        const bool lambda = declaration && kindOf(initializer) == "lambda_expression";
        const bool anonymousLambda = targets && syntaxKind == "lambda_expression" && kindOf(ts_node_parent(node)) == "expression_statement";
        const bool function = syntaxKind == "function_definition" || lambda || anonymousLambda;
        const auto container = targets ? scopeKind(syntaxKind) : std::string_view{};
        const bool access = syntaxKind == "access_specifier";
        if (!function && (!targets || (container.empty() && !access && !declaration))) return;
        const auto first = lineOf(ts_node_start_point(node));
        while (!functions.empty() && first > functions.back()->last) functions.pop_back();
        const auto* enclosing = functions.empty() ? nullptr : functions.back();
        if (enclosing != nullptr && ((!lambda && !anonymousLambda) || first <= enclosing->nameLine)) return;
        if (parseHasErrors && syntaxKind == "function_definition" && initializerFragment(node, text)) return;
        auto body = field(lambda ? initializer : node, "body");
        if (function && ts_node_is_null(body) && ts_node_named_child_count(node) != 0)
            body = ts_node_named_child(node, ts_node_named_child_count(node) - 1);
        auto finalBody = body;
        if (kindOf(body) == "try_statement") {
            const auto handler = ts_node_named_child(body, ts_node_named_child_count(body) - 1);
            finalBody = kindOf(handler) == "catch_clause" ? field(handler, "body") : TSNode{};
            body = field(body, "body");
        }
        const bool delimited = function || !container.empty();
        if (delimited && (!properCloser(body) || !properCloser(finalBody))) return;

        auto nameNode = node;
        if ((function && !anonymousLambda) || declaration) nameNode = declaredName(declarator);
        else if (!access && !anonymousLambda) nameNode = field(node, "name");
        const auto name = anonymousLambda ? std::string_view{} : sourceOf(nameNode, text);
        if (!anonymousLambda && (name.empty() || ts_node_has_error(nameNode))) return;
        auto leafNode = nameNode;
        while (kindOf(leafNode) == "qualified_identifier") leafNode = field(leafNode, "name");
        const auto leaf = anonymousLambda ? std::string_view{} : sourceOf(leafNode, text);
        if (!anonymousLambda && leaf.empty()) return;

        auto header = node;
        while (kindOf(ts_node_parent(header)) == "template_declaration")
            header = ts_node_parent(header);
        const auto nameLine = lineOf(ts_node_start_point(nameNode));
        const auto last = access ? std::max(first, accessEnd(node)) : lineOf(ts_node_end_point(node));
        if (enclosing != nullptr && last >= enclosing->last) return;
        const auto closer = delimited ? lineOf(ts_node_end_point(finalBody)) : 0;
        const auto bodyStart = function ? lineOf(ts_node_start_point(body)) : 0;
        const auto kind = function ? "function" : access ? "access" : declaration ? "declaration" : container;
        std::string qualified;
        if (!anonymousLambda)
            qualified = enclosing == nullptr ? qualifiedName(node, name, text) : enclosing->qualifiedName + "::" + std::string(name);
        if (access && qualified.size() > name.size()) qualified.replace(qualified.size() - name.size() - 2, 2, "/");
        OutlineNode result{.kind = std::string(kind), .name = std::string(leaf), .qualifiedName = std::move(qualified),
                           .first = lineOf(ts_node_start_point(header)), .last = last, .nameLine = nameLine,
                           .bodyFrom = function ? std::min(bodyStart + 1, closer) : 0, .bodyTo = function ? closer : 0,
                           .signature = scan::collapse(lines[static_cast<std::size_t>(nameLine - 1)]), .children = {}, .closer = closer};
        if (function && !anonymousLambda) {
            auto& siblings = functions.empty() ? out.nodes : functions.back()->children;
            siblings.push_back(std::move(result));
            functions.push_back(&siblings.back());
        } else {
            extras.push_back(std::move(result));
        }
    });
    if (targets && sub0canvas::detail::mergeOutlineTargets(out, std::move(extras))) out.partial = true;
}

}  // namespace

const OutlineProvider& detail::treeSitterCProvider()
{
    static const syntax::Provider provider({"treesitter-c@1", tree_sitter_c, projectC});
    return provider;
}

const OutlineProvider& detail::treeSitterCppProvider()
{
    static const syntax::Provider provider({"treesitter-cpp@1", tree_sitter_cpp, projectC});
    return provider;
}

}  // namespace sub0canvas
