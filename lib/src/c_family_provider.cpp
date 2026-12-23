#include "outline_targets.hpp"
#include "treesitter_engine.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

extern "C" const TSLanguage* tree_sitter_c();
extern "C" const TSLanguage* tree_sitter_cpp();

namespace sub0canvas {
namespace {

using namespace detail::syntax;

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

/// A scope as the address grammar writes it: `Box<T>` and `Box<int>` both name the scope `Box`.
std::string_view scopeText(TSNode scope, std::string_view text)
{
    return sourceOf(kindOf(scope) == "template_type" ? field(scope, "name") : scope, text);
}

/// The declared leaf as written, without a conversion operator's parameter list: `operator bool`, `operator const char*`.
std::string leafText(TSNode leaf, std::string_view text)
{
    const auto kind = kindOf(leaf);
    if (kind == "template_function" || kind == "template_method") return leafText(field(leaf, "name"), text);   // as a specialised class is named
    auto source = sourceOf(leaf, text);
    if (kind == "operator_cast") source = source.substr(0, source.find('('));
    source = source.substr(0, source.find_last_not_of(" \t\r\n") + 1);
    if (kind != "operator_cast" && kind != "operator_name") return std::string(source);
    // One spelling of an operator: a space only between two words (`operator new[]`, `operator const char*`, `operator()`).
    const auto word = [](char c) { return c == '_' || std::isalnum(static_cast<unsigned char>(c)); };
    std::string out;
    bool blank = false;
    for (const char c : source) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            blank = true;
            continue;
        }
        if (blank && !out.empty() && word(out.back()) && word(c)) out += ' ';
        blank = false;
        out += c;
    }
    return out;
}

/// `TEST(Suite, Name) { }` reads as a function with no return type whose parameters are bare names: a macro, named by its whole call so that each
/// one in a file has its own name. A constructor stands inside its class or is qualified by it.
std::string macroCall(TSNode function, TSNode name, std::string_view text)
{
    if (kindOf(function) != "function_definition" || !ts_node_is_null(field(function, "type")) || kindOf(name) != "identifier") return {};
    if (kindOf(ts_node_parent(function)) == "field_declaration_list") return {};
    const auto declarator = field(function, "declarator");
    const auto parameters = field(declarator, "parameters");
    if (kindOf(declarator) != "function_declarator" || ts_node_is_null(parameters) || ts_node_named_child_count(parameters) == 0) return {};
    for (auto p = ts_node_named_child(parameters, 0); !ts_node_is_null(p); p = ts_node_next_named_sibling(p))
        if (kindOf(p) != "parameter_declaration" || !ts_node_is_null(field(p, "declarator")) || kindOf(field(p, "type")) != "type_identifier") return {};
    std::string call(sourceOf(name, text));
    for (const char c : sourceOf(parameters, text))
        if (!std::isspace(static_cast<unsigned char>(c))) call += c;
    return call;
}

/// A declarator's name with each scope written by `scopeText`: `ns::Box<T>::get` reads `ns::Box::get`.
std::string declaredPath(TSNode name, std::string_view text)
{
    std::string path;
    while (kindOf(name) == "qualified_identifier") {
        path += scopeText(field(name, "scope"), text);
        path += "::";
        name = field(name, "name");
    }
    return path + std::string(leafText(name, text));
}

std::string qualifiedName(TSNode node, std::string_view name, std::string_view text)
{
    if (name.starts_with("::")) return std::string(name.substr(2));
    std::vector<std::string_view> scopes;
    for (auto parent = ts_node_parent(node); !ts_node_is_null(parent); parent = ts_node_parent(parent)) {
        if (scopeKind(kindOf(parent)).empty()) continue;
        const auto scope = scopeText(field(parent, "name"), text);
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

/// A declaration macro the grammar reads as a stray type: `EXPORT_API void run()`, `void STDCALL run()` and `LINKAGE EXPORT void run()` leave
/// identifiers alone in an ERROR node before the declarator. The definition around it is intact.
bool declarationMacro(TSNode error)
{
    const auto count = ts_node_named_child_count(error);
    if (count == 0) return false;
    for (std::uint32_t i = 0; i < count; ++i)
        if (kindOf(ts_node_named_child(error, i)) != "identifier") return false;
    const auto owner = ts_node_parent(error);
    const auto kind = kindOf(owner);
    if (kind != "function_definition" && kind != "declaration" && kind != "field_declaration") return false;
    const auto declarator = field(owner, "declarator");
    return !ts_node_is_null(declarator) && ts_node_end_byte(error) <= ts_node_start_byte(declarator);
}

/// Whether `node` lies in a definition's header, where an error can change the name or the span, rather than inside a body.
bool inHeader(TSNode node)
{
    for (auto parent = ts_node_parent(node); !ts_node_is_null(parent); parent = ts_node_parent(parent)) {
        const auto kind = kindOf(parent);
        if (kind == "compound_statement" || kind == "field_declaration_list" || kind == "declaration_list") return false;
        if (kind == "function_definition" || kind == "lambda_expression" || !scopeKind(kind).empty()) {
            const auto body = field(parent, "body");
            return ts_node_is_null(body) || ts_node_start_byte(node) < ts_node_start_byte(body);
        }
    }
    return false;
}

/// Whether an error can change which blocks exist or where they end: a missing or stray brace, or damage in a definition's header. An error
/// inside a body, such as a macro statement with no `;`, leaves every block's span bounded by its own braces (docs/clean/block-discovery/spec.md S29).
bool structural(TSNode node, std::string_view text)
{
    if (ts_node_is_missing(node)) {
        const auto kind = kindOf(node);
        return kind == "}" || kind == "{" || (inHeader(node) && !syntheticPlaceholder(node, text));
    }
    if (declarationMacro(node)) return false;
    return sourceOf(node, text).find_first_of("{}") != std::string_view::npos || inHeader(node);
}

/// A conditional the grammar cannot place, such as `#if` inside a constructor's initializer list, is an ERROR that starts with the directive.
/// The byte ranges of those directive lines, continuation lines included, so both branches read as one text.
void strayDirectives(const Tree& tree, std::string_view text, std::vector<std::pair<std::uint32_t, std::uint32_t>>& lines)
{
    walk(tree, [&](TSNode node) {
        if (!ts_node_is_error(node)) return;
        const auto from = ts_node_start_byte(node);
        if (from >= text.size() || text[from] != '#') return;
        auto to = text.find('\n', from);
        const auto continued = [&] { return to > from && (text[to - 1] == '\\' || (text[to - 1] == '\r' && to - 1 > from && text[to - 2] == '\\')); };
        while (to != std::string_view::npos && continued()) to = text.find('\n', to + 1);
        lines.emplace_back(from, static_cast<std::uint32_t>(std::min(to, text.size())));
    });
}

/// What a node is to the walks over a whole tree, which ask it of every node. Looked up by its symbol: comparing names cost more than the walk.
enum class Syntax : std::uint8_t { other, functionDefinition, declaration, lambda, accessSpecifier, scope };

std::vector<Syntax> syntaxTable(const TSLanguage* language)
{
    std::vector<Syntax> table(ts_language_symbol_count(language), Syntax::other);
    for (std::size_t i = 0; i < table.size(); ++i) {
        if (ts_language_symbol_type(language, static_cast<TSSymbol>(i)) != TSSymbolTypeRegular) continue;
        const std::string_view name = ts_language_symbol_name(language, static_cast<TSSymbol>(i));
        if (name == "function_definition") table[i] = Syntax::functionDefinition;
        else if (name == "declaration" || name == "field_declaration" || name == "alias_declaration" || name == "type_definition" ||
                 name == "namespace_alias_definition") table[i] = Syntax::declaration;
        else if (name == "lambda_expression") table[i] = Syntax::lambda;
        else if (name == "access_specifier") table[i] = Syntax::accessSpecifier;
        else if (!scopeKind(name).empty()) table[i] = Syntax::scope;
    }
    return table;
}

/// What each node of `tree`, a C or C++ one, is.
class Classified
{
public:
    explicit Classified(const Tree& tree) : table_(of(ts_tree_language(tree.get()))) {}
    [[nodiscard]] Syntax operator()(TSNode node) const
    {
        const std::size_t symbol = ts_node_symbol(node);   // an error's is past every table
        return symbol < table_.size() ? table_[symbol] : Syntax::other;
    }

private:
    static const std::vector<Syntax>& of(const TSLanguage* language)
    {
        static const std::vector<Syntax> c = syntaxTable(tree_sitter_c()), cpp = syntaxTable(tree_sitter_cpp());
        return language == tree_sitter_c() ? c : cpp;
    }
    const std::vector<Syntax>& table_;
};

/// `class EXPORT_API Widget {` reads as a function `Widget` returning `class EXPORT_API`, and its members are lost. A valid definition's declarator
/// declares a function, so a bare identifier there marks the class keyword's name as a macro: its byte range, from the `function_definition` given.
void classMacro(TSNode node, std::vector<std::pair<std::uint32_t, std::uint32_t>>& macros)
{
    if (kindOf(field(node, "declarator")) != "identifier") return;
    const auto type = field(node, "type");
    if (scopeKind(kindOf(type)).empty() || !ts_node_is_null(field(type, "body"))) return;
    const auto macro = field(type, "name");
    if (kindOf(macro) == "type_identifier") macros.emplace_back(ts_node_start_byte(macro), ts_node_end_byte(macro));
}

constexpr int kPreprocessRounds = 4;   ///< a class inside a misread class is found only once its owner reads correctly

void projectC(TSParser* parser, const Tree& parsed, std::string_view original, OutlineDetail detail, Outline& out)
{
    // The grammar has no preprocessor: overwrite class macros and stray directives with spaces, which keeps every line and byte offset, and parse
    // again. Names come from the blanked text, signatures from the original lines. Class macros are looked for while projecting, since a file seldom has
    // one: a round that finds any is thrown away.
    const Tree* read = &parsed;
    std::string blanked;
    Tree reparsed;
    const auto lines = scan::splitViews(original);
    const bool targets = detail == OutlineDetail::foldTargets;
    std::vector<OutlineNode> extras;
    for (int round = 0;; ++round) {
        const Tree& tree = *read;
        if (!tree) break;
        const std::string_view text = blanked.empty() ? original : std::string_view(blanked);
        const bool parseHasErrors = damaged(tree);
        const bool preprocess = round < kPreprocessRounds;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> ranges;   // what to blank before reading again
        if (preprocess && parseHasErrors) strayDirectives(tree, text, ranges);
        out.nodes.clear();
        out.partial = false;
        extras.clear();
        if (targets) sub0canvas::detail::leadingTargets(extras, lines, sub0canvas::detail::kCFamilyLeading);

        std::vector<OutlineNode*> functions;
        walk(tree, [&, syntax = Classified(tree)](TSNode node) {
            const Syntax what = syntax(node);
            if (preprocess && what == Syntax::functionDefinition) classMacro(node, ranges);
            if (!ranges.empty()) return;   // this round is thrown away
            if (parseHasErrors && !out.partial)
                out.partial = (ts_node_is_error(node) || ts_node_is_missing(node)) && structural(node, text);
            if (what == Syntax::other) return;
            const auto syntaxKind = kindOf(node);
            const bool aliased = syntaxKind == "alias_declaration" || syntaxKind == "namespace_alias_definition";
            const bool declaration = syntaxKind == "declaration" || syntaxKind == "field_declaration" || syntaxKind == "type_definition" || aliased;
            const auto declarator = declaration || syntaxKind == "function_definition" ? field(node, "declarator") : TSNode{};
            const auto initializer = kindOf(declarator) == "init_declarator" ? field(declarator, "value") : TSNode{};
            // An assigned lambda is an identity block, named by what holds it.
            const bool lambda = declaration && kindOf(initializer) == "lambda_expression";
            const bool anonymousLambda = targets && syntaxKind == "lambda_expression" && kindOf(ts_node_parent(node)) == "expression_statement";
            // `= default` and `= delete` define a member with no body: a declaration, named as any other.
            bool bodiless = false;
            if (syntaxKind == "function_definition")
                for (std::uint32_t i = 0; i < ts_node_named_child_count(node) && !bodiless; ++i) {
                    const auto part = kindOf(ts_node_named_child(node, i));
                    bodiless = part == "default_method_clause" || part == "delete_method_clause";
                }
            const bool function = !bodiless && (syntaxKind == "function_definition" || lambda || anonymousLambda);
            const auto container = targets ? scopeKind(syntaxKind) : std::string_view{};
            const bool access = syntaxKind == "access_specifier" && kindOf(ts_node_parent(node)) == "field_declaration_list";   // not a base clause's
            if (!function && (!targets || (container.empty() && !access && !declaration && !bodiless))) return;
            const auto first = lineOf(ts_node_start_point(node));
            while (!functions.empty() && first > functions.back()->last) functions.pop_back();
            auto* enclosing = functions.empty() ? nullptr : functions.back();
            // A second definition on a one-line function's line has no block of its own; it is still named.
            if (targets && syntaxKind == "function_definition" && enclosing != nullptr && enclosing->first == enclosing->last && first == enclosing->first) {
                const auto written = declaredPath(declaredName(declarator), text);
                if (!written.empty()) enclosing->members.push_back({"function", qualifiedName(node, written, text)});
            }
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
            if (syntaxKind == "type_definition") nameNode = field(node, "declarator");
            else if ((function && !anonymousLambda) || (declaration && !aliased) || bodiless) nameNode = declaredName(field(node, "declarator"));
            else if (!access && !anonymousLambda) nameNode = field(node, "name");
            const std::string macro = macroCall(node, nameNode, text);
            const std::string name = anonymousLambda ? std::string()
                                     : !macro.empty()   ? macro
                                     : container.empty() ? declaredPath(nameNode, text)
                                                         : std::string(scopeText(nameNode, text));
            if (!anonymousLambda && (name.empty() || ts_node_has_error(nameNode))) return;
            auto leafNode = nameNode;
            while (kindOf(leafNode) == "qualified_identifier") leafNode = field(leafNode, "name");
            const std::string leaf = anonymousLambda ? std::string()
                                     : !macro.empty()   ? macro
                                     : container.empty() ? leafText(leafNode, text)
                                                         : std::string(scopeText(leafNode, text));
            if (!anonymousLambda && leaf.empty()) return;

            auto header = node;
            while (kindOf(ts_node_parent(header)) == "template_declaration")
                header = ts_node_parent(header);
            const auto nameLine = lineOf(ts_node_start_point(nameNode));
            const auto last = access ? std::max(first, accessEnd(node)) : lineOf(ts_node_end_point(node));
            if (enclosing != nullptr && last >= enclosing->last) return;
            const auto closer = delimited ? lineOf(ts_node_end_point(finalBody)) : 0;
            const auto bodyStart = function ? lineOf(ts_node_start_point(body)) : 0;
            const auto kind = function ? "function" : access ? "access" : declaration || bodiless ? "declaration" : container;
            std::string qualified;
            if (!anonymousLambda)
                qualified = enclosing == nullptr ? qualifiedName(node, name, text) : enclosing->qualifiedName + "::" + name;
            OutlineNode result{.kind = std::string(kind), .name = leaf, .qualifiedName = std::move(qualified),
                               .first = withDocComments(header, lineOf(ts_node_start_point(header)), lines), .last = last, .nameLine = nameLine,
                               .bodyFrom = function ? std::min(bodyStart + 1, closer) : 0, .bodyTo = function ? closer : 0,
                               .signature = scan::signatureOf(lines[static_cast<std::size_t>(nameLine - 1)]), .children = {}, .closer = closer};
            // Damage or blanking elsewhere in a file (a macro-heavy header, a stray directive) says nothing about this function's own lines.
            const auto from = ts_node_start_byte(header), to = ts_node_end_byte(header);
            const bool untouched = !ts_node_has_error(header) && (blanked.empty() || blanked.compare(from, to - from, original, from, to - from) == 0);
            if (untouched) {
                const auto begin = ts_node_start_point(header), end = ts_node_end_point(header);
                // Check the original bytes at both ends. A second same-line declaration need not have its own outline node.
                result.wholeLines = result.first <= lineOf(begin) && result.last == lineOf(end) &&   // leading doc comments are whole lines of the span
                    begin.row < lines.size() && end.row < lines.size() &&
                    lines[begin.row].substr(0, begin.column).find_first_not_of(" \t") == std::string_view::npos &&
                    lines[end.row].substr(end.column).find_first_not_of(" \t\r") == std::string_view::npos;
            }
            if (syntaxKind == "enum_specifier")
                for (std::uint32_t i = 0; i < ts_node_named_child_count(body); ++i)
                    if (const auto value = ts_node_named_child(body, i); kindOf(value) == "enumerator")
                        result.members.push_back({"enumerator", result.qualifiedName + "::" + std::string(sourceOf(field(value, "name"), text))});
            if (declaration && !aliased && syntaxKind != "type_definition") {   // `int first, last;` names both
                bool further = false;
                for (std::uint32_t i = 0; i < ts_node_child_count(node); ++i) {
                    const char* part = ts_node_field_name_for_child(node, i);
                    if (!part || std::string_view(part) != "declarator") continue;
                    if (std::exchange(further, true))
                        if (const auto other = declaredPath(declaredName(ts_node_child(node, i)), text); !other.empty())
                            result.members.push_back({"declaration", qualifiedName(node, other, text)});
                }
            }
            if (function && !anonymousLambda) {
                auto& siblings = functions.empty() ? out.nodes : functions.back()->children;
                siblings.push_back(std::move(result));
                functions.push_back(&siblings.back());
            } else {
                extras.push_back(std::move(result));
            }
        });
        if (ranges.empty()) break;
        if (blanked.empty()) blanked.assign(original);
        for (const auto& [from, to] : ranges) blanked.replace(from, to - from, to - from, ' ');
        reparsed = parse(parser, blanked);
        read = &reparsed;
    }
    std::ranges::stable_sort(extras, [](const OutlineNode& a, const OutlineNode& b) { return a.first != b.first ? a.first < b.first : a.last > b.last; });
    if (targets && sub0canvas::detail::mergeOutlineTargets(out, std::move(extras))) out.partial = true;
}

}  // namespace

const OutlineProvider& detail::treeSitterCProvider()
{
    static const syntax::Provider provider({"treesitter-c@2", tree_sitter_c, projectC, false, {syntax::kinds::kFunction, syntax::kinds::kContainers}});
    return provider;
}

const OutlineProvider& detail::treeSitterCppProvider()
{
    static const syntax::Provider provider({"treesitter-cpp@2", tree_sitter_cpp, projectC, false, {syntax::kinds::kFunction, syntax::kinds::kContainers}});
    return provider;
}

}  // namespace sub0canvas
