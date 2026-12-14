// The languages whose blocks are declarations (Go, Rust, Java, C#, Kotlin, Swift, Objective-C): one projection, each language a table of the syntax
// nodes that matter and how it writes a name (docs/clean/block-discovery/spec.md S31). Functions with a body are identity blocks; types, namespaces, members and
// declarations without a body are fold targets only.
#include "outline_targets.hpp"
#include "treesitter_engine.hpp"

#include <algorithm>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

extern "C" const TSLanguage* tree_sitter_go();
extern "C" const TSLanguage* tree_sitter_rust();
extern "C" const TSLanguage* tree_sitter_java();
extern "C" const TSLanguage* tree_sitter_c_sharp();
extern "C" const TSLanguage* tree_sitter_kotlin();
extern "C" const TSLanguage* tree_sitter_swift();
extern "C" const TSLanguage* tree_sitter_objc();

namespace sub0canvas {
namespace {

using namespace detail::syntax;

enum class Role
{
    function,    ///< an identity block when it has a body, else a declaration
    container,   ///< a type or namespace: it qualifies what it holds
    member,      ///< a field or other declaration of a container
};

struct Rule
{
    std::string_view node;   ///< the grammar's node type
    std::string_view kind;   ///< the outline kind
    Role role;
};

/// A declared name: where it is written, the leaf, and a qualifier the declaration itself writes (a Go receiver).
struct Name
{
    TSNode at{};
    std::string leaf, qualifier;
};

struct Declarations
{
    std::span<const Rule> rules;
    std::string_view separator;
    detail::LeadingSyntax leading;
    Name (*name)(TSNode, std::string_view);
    std::string_view before;   ///< the node type of attributes written as siblings before a declaration, "" when they are inside it
};

/// A type's name without its pointer, generic or nullable dressing: `*Stack[T]` and `Stack<T>` both name `Stack`.
std::string bare(std::string_view type)
{
    const auto from = type.find_first_not_of("*& ");
    if (from == std::string_view::npos) return {};
    type.remove_prefix(from);
    return std::string(type.substr(0, type.find_first_of("<[?! \t\r\n")));
}

Name written(TSNode at, std::string_view text)
{
    return {at, std::string(sourceOf(at, text)), {}};
}

Name fieldName(TSNode node, std::string_view text) { return written(field(node, "name"), text); }

Name javaName(TSNode node, std::string_view text)
{
    return fieldName(kindOf(node) == "field_declaration" ? field(node, "declarator") : node, text);
}

Name goName(TSNode node, std::string_view text)
{
    auto name = fieldName(node, text);
    if (kindOf(node) == "method_declaration") {
        const auto parameter = namedChild(field(node, "receiver"), "parameter_declaration");
        name.qualifier = bare(sourceOf(field(parameter, "type"), text));
    }
    return name;
}

/// An `impl` is named by the type it is for, without references, pointers, generics or `dyn`; a tuple or slice keeps its written form.
Name rustName(TSNode node, std::string_view text)
{
    if (kindOf(node) != "impl_item") return fieldName(node, text);
    const auto written = field(node, "type");
    auto type = written;
    for (;;) {
        const auto kind = kindOf(type);
        const auto inner = kind == "reference_type" || kind == "pointer_type" || kind == "generic_type" ? field(type, "type")
                           : kind == "dynamic_type" ? field(type, "trait")
                                                    : TSNode{};
        if (ts_node_is_null(inner)) break;
        type = inner;
    }
    return {written, scan::collapse(sourceOf(type, text)), {}};
}

Name csharpName(TSNode node, std::string_view text)
{
    const auto kind = kindOf(node);
    if (kind == "destructor_declaration") {
        auto name = fieldName(node, text);
        if (!name.leaf.empty()) name.leaf.insert(0, "~");
        return name;
    }
    if (kind == "operator_declaration") {
        const auto symbol = field(node, "operator");
        return {symbol, "operator" + std::string(sourceOf(symbol, text)), {}};
    }
    if (kind == "conversion_operator_declaration") {
        const auto type = field(node, "type");
        return {type, "operator " + std::string(sourceOf(type, text)), {}};
    }
    if (kind == "field_declaration" || kind == "event_field_declaration")
        return fieldName(namedChild(namedChild(node, "variable_declaration"), "variable_declarator"), text);
    return fieldName(node, text);
}

Name kotlinName(TSNode node, std::string_view text)
{
    const auto kind = kindOf(node);
    if (kind == "secondary_constructor") return {node, "constructor", {}};
    if (kind == "companion_object") {
        const auto own = field(node, "name");
        return ts_node_is_null(own) ? Name{node, "Companion", {}} : written(own, text);
    }
    if (kind == "property_declaration") return written(namedChild(namedChild(node, "variable_declaration"), "identifier"), text);
    if (kind == "function_declaration") {
        auto name = fieldName(node, text);
        // An extension function: the receiver type is written before the name.
        for (auto child = ts_node_named_child(node, 0); !ts_node_is_null(child) && !ts_node_eq(child, name.at); child = ts_node_next_named_sibling(child))
            if (kindOf(child) == "user_type" || kindOf(child) == "nullable_type") name.qualifier = bare(sourceOf(child, text));
        return name;
    }
    return fieldName(node, text);
}

Name swiftName(TSNode node, std::string_view text)
{
    const auto kind = kindOf(node);
    if (kind == "init_declaration") return {node, "init", {}};
    if (kind == "deinit_declaration") return {node, "deinit", {}};
    if (kind == "property_declaration" || kind == "protocol_property_declaration") {
        const auto pattern = field(node, "name");
        const auto bound = field(pattern, "bound_identifier");
        return written(ts_node_is_null(bound) ? pattern : bound, text);
    }
    auto name = fieldName(node, text);
    if (kind == "class_declaration") name.leaf = bare(name.leaf);   // `extension Array<Int>`
    return name;
}

/// A method is named by its selector, `bar:baz:`, and a C function by its declarator.
Name objcName(TSNode node, std::string_view text)
{
    const auto kind = kindOf(node);
    if (kind == "method_definition" || kind == "method_declaration") {
        Name name;
        for (auto child = ts_node_named_child(node, 0); !ts_node_is_null(child); child = ts_node_next_named_sibling(child)) {
            if (kindOf(child) == "method_parameter") name.leaf += ':';   // a part with no keyword adds only its colon
            if (kindOf(child) != "identifier") continue;
            if (ts_node_is_null(name.at)) name.at = child;
            name.leaf += sourceOf(child, text);
        }
        return name;
    }
    if (kind == "function_definition") {
        auto declarator = field(node, "declarator");
        while (!ts_node_is_null(declarator) && kindOf(declarator) != "identifier")
            declarator = kindOf(declarator) == "parenthesized_declarator" ? ts_node_named_child(declarator, 0) : field(declarator, "declarator");
        return written(declarator, text);
    }
    return written(namedChild(node, "identifier"), text);
}

constexpr Rule kGo[] = {
    {"function_declaration", "function", Role::function}, {"method_declaration", "method", Role::function},
    {"type_spec", "struct", Role::container}, {"field_declaration", "declaration", Role::member}, {"method_elem", "declaration", Role::member},
};
constexpr Rule kRust[] = {
    {"function_item", "function", Role::function}, {"function_signature_item", "declaration", Role::function},
    {"mod_item", "namespace", Role::container}, {"impl_item", "class", Role::container}, {"trait_item", "interface", Role::container},
    {"struct_item", "struct", Role::container}, {"enum_item", "enum", Role::container}, {"union_item", "union", Role::container},
    {"macro_definition", "declaration", Role::member}, {"field_declaration", "declaration", Role::member},
};
constexpr Rule kJava[] = {
    {"method_declaration", "method", Role::function}, {"constructor_declaration", "method", Role::function},
    {"compact_constructor_declaration", "method", Role::function},
    {"class_declaration", "class", Role::container}, {"interface_declaration", "interface", Role::container},
    {"enum_declaration", "enum", Role::container}, {"record_declaration", "class", Role::container},
    {"annotation_type_declaration", "interface", Role::container}, {"field_declaration", "declaration", Role::member},
};
constexpr Rule kCSharp[] = {
    {"method_declaration", "method", Role::function}, {"constructor_declaration", "method", Role::function},
    {"destructor_declaration", "method", Role::function}, {"operator_declaration", "method", Role::function},
    {"conversion_operator_declaration", "method", Role::function}, {"local_function_statement", "function", Role::function},
    {"namespace_declaration", "namespace", Role::container}, {"class_declaration", "class", Role::container},
    {"struct_declaration", "struct", Role::container}, {"interface_declaration", "interface", Role::container},
    {"enum_declaration", "enum", Role::container}, {"record_declaration", "class", Role::container},
    {"field_declaration", "declaration", Role::member}, {"event_field_declaration", "declaration", Role::member},
    {"property_declaration", "declaration", Role::member},
};
constexpr Rule kKotlin[] = {
    {"function_declaration", "function", Role::function}, {"secondary_constructor", "method", Role::function},
    {"class_declaration", "class", Role::container}, {"object_declaration", "class", Role::container},
    {"companion_object", "class", Role::container}, {"property_declaration", "declaration", Role::member},
};
constexpr Rule kSwift[] = {
    {"function_declaration", "function", Role::function}, {"init_declaration", "method", Role::function},
    {"deinit_declaration", "method", Role::function}, {"protocol_function_declaration", "declaration", Role::function},
    {"class_declaration", "class", Role::container}, {"protocol_declaration", "interface", Role::container},
    {"property_declaration", "declaration", Role::member}, {"protocol_property_declaration", "declaration", Role::member},
};
constexpr Rule kObjC[] = {
    {"method_definition", "method", Role::function}, {"method_declaration", "declaration", Role::function},
    {"function_definition", "function", Role::function},
    {"class_interface", "interface", Role::container}, {"class_implementation", "class", Role::container},
    {"protocol_declaration", "interface", Role::container},
};

const Declarations kGoDeclarations{kGo, ".", {"//", true, {"import ", "package "}, "#imports", "", true}, goName, ""};
const Declarations kRustDeclarations{kRust, "::", {"//", true, {"use ", "extern crate "}, "#imports", ""}, rustName, "attribute_item"};
const Declarations kJavaDeclarations{kJava, ".", {"//", true, {"import ", "package "}, "#imports", ""}, javaName, ""};
const Declarations kCSharpDeclarations{kCSharp, ".", {"//", true, {"using ", "global using "}, "#imports", ""}, csharpName, ""};
const Declarations kKotlinDeclarations{kKotlin, ".", {"//", true, {"import ", "package "}, "#imports", ""}, kotlinName, ""};
const Declarations kSwiftDeclarations{kSwift, ".", {"//", true, {"import ", {}}, "#imports", ""}, swiftName, ""};
const Declarations kObjCDeclarations{kObjC, ".", {"//", true, {"#import", "#include"}, "#includes", ""}, objcName, ""};

/// The body of a declaration: the `body` field, or the child that is one where the grammar names no field.
TSNode bodyOf(TSNode node)
{
    if (const auto body = field(node, "body"); !ts_node_is_null(body)) return body;
    for (auto child = ts_node_named_child(node, 0); !ts_node_is_null(child); child = ts_node_next_named_sibling(child)) {
        const auto kind = kindOf(child);
        if (kind == "function_body" || kind == "block" || kind == "compound_statement" || kind == "class_body" || kind == "enum_class_body") return child;
    }
    return {};
}

/// The line that closes a body or a container, 0 when nothing does.
int closerOf(TSNode node, std::string_view text, std::size_t lines)
{
    const auto source = sourceOf(node, text);
    return source.ends_with('}') || source.ends_with("@end") ? endLine(node, lines) : 0;
}

/// The outline kind where one node type covers several of the language's kinds.
std::string_view refinedKind(TSNode node, std::string_view kind)
{
    const auto type = kindOf(node);
    if (type == "type_spec") {
        const auto of = kindOf(field(node, "type"));
        return of == "struct_type" ? "struct" : of == "interface_type" ? "interface" : "declaration";
    }
    if (type == "class_declaration") {
        for (std::uint32_t i = 0; i < ts_node_child_count(node); ++i) {   // Swift writes struct, enum and extension as classes
            const auto word = kindOf(ts_node_child(node, i));
            if (word == "struct") return "struct";
            if (word == "enum") return "enum";
            if (word == "interface") return "interface";
        }
    }
    return kind;
}

/// The first line of a declaration, with the attributes written before it.
int firstLine(TSNode node, const Declarations& language, const std::vector<std::string_view>& lines)
{
    auto first = node;
    while (!language.before.empty()) {
        const auto previous = ts_node_prev_named_sibling(first);
        if (kindOf(previous) != language.before) break;
        first = previous;
    }
    return withDocComments(first, lineOf(ts_node_start_point(first)), lines);
}

void project(const Declarations& language, const Tree& tree, std::string_view text, OutlineDetail detail, Outline& out)
{
    out.partial = damaged(tree);
    const auto lines = scan::splitViews(text);
    const bool targets = detail == OutlineDetail::foldTargets;
    std::vector<OutlineNode> extras;   // a block wins over a fold target of the same lines, so `class C { f() {} }` on one line keeps `f`
    if (targets) detail::leadingTargets(extras, lines, language.leading);

    struct Scope
    {
        std::uint32_t end;
        std::string path;
        bool callable;
    };
    std::vector<Scope> scopes;
    // C# can name one namespace for the rest of the file, which is not an ancestor of what follows.
    std::string filePrefix;
    const auto root = ts_tree_root_node(tree.get());
    if (const auto space = namedChild(root, "file_scoped_namespace_declaration"); !ts_node_is_null(space))
        filePrefix = std::string(sourceOf(field(space, "name"), text)) + std::string(language.separator);

    walk(tree, [&](TSNode node) {
        if (!ts_node_is_named(node)) return;
        const auto type = kindOf(node);
        const auto rule = std::ranges::find(language.rules, type, &Rule::node);
        if (rule == language.rules.end()) return;
        while (!scopes.empty() && ts_node_start_byte(node) >= scopes.back().end) scopes.pop_back();
        if (rule->role == Role::member && !scopes.empty() && scopes.back().callable) return;

        const auto name = language.name(node, text);
        if (name.leaf.empty() || (!ts_node_is_null(name.at) && !ts_node_eq(name.at, node) && ts_node_has_error(name.at))) return;
        const std::string separator(language.separator);
        std::string qualified = scopes.empty() ? filePrefix : scopes.back().path + separator;
        if (!name.qualifier.empty()) qualified += name.qualifier + separator;
        qualified += name.leaf;

        const auto body = bodyOf(node);
        const bool function = rule->role == Role::function && !ts_node_is_null(body);
        if (rule->role != Role::member) scopes.push_back({ts_node_end_byte(node), qualified, rule->role == Role::function});
        if (!function && !targets) return;

        // `type Name struct {}` spans from the `type` keyword.
        auto whole = node;
        if (type == "type_spec" && ts_node_start_point(ts_node_parent(node)).row == ts_node_start_point(node).row) whole = ts_node_parent(node);
        const int last = endLine(whole, lines.size());
        const int nameLine = ts_node_is_null(name.at) ? lineOf(ts_node_start_point(node)) : lineOf(ts_node_start_point(name.at));
        const int closer = function ? closerOf(body, text, lines.size()) : rule->role == Role::container ? closerOf(whole, text, lines.size()) : 0;
        const int bodyFrom = function && closer ? std::min(lineOf(ts_node_start_point(body)) + 1, closer) : 0;
        const std::string_view kind = function ? rule->kind : rule->role == Role::function ? std::string_view("declaration") : refinedKind(node, rule->kind);
        // The statement must start and end its lines apart from whitespace, so a line-based edit cannot clip a neighbour on the same line.
        const auto begin = ts_node_start_point(whole), end = ts_node_end_point(whole);
        const bool wholeLines = function && !ts_node_has_error(whole) && last == lineOf(end) && begin.row < lines.size() && end.row < lines.size() &&
            lines[begin.row].substr(0, begin.column).find_first_not_of(" \t") == std::string_view::npos &&
            lines[end.row].substr(end.column).find_first_not_of(" \t\r") == std::string_view::npos;
        (function ? out.nodes : extras).push_back({.kind = std::string(kind), .name = name.leaf, .qualifiedName = std::move(qualified), .first = std::min(firstLine(whole, language, lines), nameLine),
                         .last = last, .nameLine = nameLine, .bodyFrom = bodyFrom, .bodyTo = bodyFrom ? closer : 0,
                         .signature = scan::signatureOf(lines[static_cast<std::size_t>(nameLine - 1)]), .children = {}, .closer = closer,
                         .separator = language.separator, .wholeLines = wholeLines});
    });
    const auto order = [](const OutlineNode& a, const OutlineNode& b) { return a.first != b.first ? a.first < b.first : a.last > b.last; };
    detail::keepFirstOfSharedLines(out.nodes);
    std::ranges::stable_sort(out.nodes, order);
    std::ranges::stable_sort(extras, order);
    detail::keepBlocksWhole(extras, out.nodes);
    if (detail::mergeOutlineTargets(out, std::move(extras))) out.partial = true;
}

template<const Declarations& language>
void projectDeclarations(TSParser*, const Tree& tree, std::string_view text, OutlineDetail detail, Outline& out)
{
    project(language, tree, text, detail, out);
}

}  // namespace

const OutlineProvider& detail::treeSitterGoProvider()
{
    static const syntax::Provider provider({"treesitter-go@1", tree_sitter_go, projectDeclarations<kGoDeclarations>, false, {syntax::kinds::kCallable, syntax::kinds::kContainers}});
    return provider;
}

const OutlineProvider& detail::treeSitterRustProvider()
{
    static const syntax::Provider provider({"treesitter-rust@1", tree_sitter_rust, projectDeclarations<kRustDeclarations>, false, {syntax::kinds::kCallable, syntax::kinds::kContainers}});
    return provider;
}

const OutlineProvider& detail::treeSitterJavaProvider()
{
    static const syntax::Provider provider({"treesitter-java@1", tree_sitter_java, projectDeclarations<kJavaDeclarations>, false, {syntax::kinds::kCallable, syntax::kinds::kContainers}});
    return provider;
}

const OutlineProvider& detail::treeSitterCSharpProvider()
{
    static const syntax::Provider provider({"treesitter-csharp@1", tree_sitter_c_sharp, projectDeclarations<kCSharpDeclarations>, false, {syntax::kinds::kCallable, syntax::kinds::kContainers}});
    return provider;
}

const OutlineProvider& detail::treeSitterKotlinProvider()
{
    static const syntax::Provider provider({"treesitter-kotlin@1", tree_sitter_kotlin, projectDeclarations<kKotlinDeclarations>, false, {syntax::kinds::kCallable, syntax::kinds::kContainers}});
    return provider;
}

const OutlineProvider& detail::treeSitterSwiftProvider()
{
    static const syntax::Provider provider({"treesitter-swift@1", tree_sitter_swift, projectDeclarations<kSwiftDeclarations>, true, {syntax::kinds::kCallable, syntax::kinds::kContainers}});
    return provider;
}

const OutlineProvider& detail::treeSitterObjCProvider()
{
    static const syntax::Provider provider({"treesitter-objc@1", tree_sitter_objc, projectDeclarations<kObjCDeclarations>, false, {syntax::kinds::kCallable, syntax::kinds::kContainers}});
    return provider;
}

}  // namespace sub0canvas
