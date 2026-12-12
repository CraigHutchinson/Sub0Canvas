/// Markup, style, data and prose: HTML, CSS, JSON, YAML, TOML, XML and Markdown. A format that carries other languages only says where each stretch is and what the
/// source calls it (`EmbeddedRegion`); `Languages` decides what it really is and reads it (docs/clean/block-discovery/spec.md section 4).
#include "outline_targets.hpp"
#include "treesitter_engine.hpp"

#include <algorithm>
#include <cctype>
#include <string>
#include <utility>
#include <vector>

extern "C" const TSLanguage* tree_sitter_html();
extern "C" const TSLanguage* tree_sitter_css();
extern "C" const TSLanguage* tree_sitter_json();
extern "C" const TSLanguage* tree_sitter_markdown();
extern "C" const TSLanguage* tree_sitter_yaml();
extern "C" const TSLanguage* tree_sitter_toml();
extern "C" const TSLanguage* tree_sitter_xml();

namespace sub0canvas {
namespace {

using namespace detail::syntax;

/// The last line a node writes on: a node that ends with its newline does not reach the next line.
int endLine(TSNode node)
{
    const auto end = ts_node_end_point(node);
    return end.column == 0 && end.row > ts_node_start_point(node).row ? static_cast<int>(end.row) : lineOf(end);
}

std::string_view trimmedLine(std::string_view line)
{
    const auto from = line.find_first_not_of(" \t\r");
    return from == line.npos ? std::string_view{} : line.substr(from);
}

std::string lowered(std::string_view text)
{
    std::string out(text);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

/// The node's bytes, less the named children of the kinds that belong to the container (a quote or list marker repeated on each line).
void embed(Outline& out, TSNode node, std::string hint, bool identities, std::string_view container = {})
{
    if (ts_node_is_null(node)) return;
    std::vector<ByteRange> ranges;
    std::size_t from = ts_node_start_byte(node);
    if (!container.empty())
        for (auto child = ts_node_named_child(node, 0); !ts_node_is_null(child); child = ts_node_next_named_sibling(child)) {
            if (kindOf(child) != container) continue;
            if (ts_node_start_byte(child) > from) ranges.push_back({from, ts_node_start_byte(child)});
            from = ts_node_end_byte(child);
        }
    if (ts_node_end_byte(node) > from) ranges.push_back({from, ts_node_end_byte(node)});
    if (!ranges.empty()) out.embedded.push_back({std::move(ranges), std::move(hint), identities, {}, {}});
}

void finish(Outline& out, std::vector<OutlineNode> nodes)
{
    if (detail::mergeOutlineTargets(out, std::move(nodes))) out.partial = true;
}

// ---- HTML ------------------------------------------------------------------------------------------------------------------------------------------------

struct Tag
{
    std::string name, id, type, lang;
};

Tag readTag(TSNode start, std::string_view text)
{
    Tag tag;
    for (auto child = ts_node_named_child(start, 0); !ts_node_is_null(child); child = ts_node_next_named_sibling(child)) {
        if (kindOf(child) == "tag_name") tag.name = lowered(sourceOf(child, text));
        if (kindOf(child) != "attribute") continue;
        const auto attribute = lowered(sourceOf(namedChild(child, "attribute_name"), text));
        auto value = namedChild(child, "attribute_value");
        if (ts_node_is_null(value)) value = namedChild(namedChild(child, "quoted_attribute_value"), "attribute_value");
        if (attribute == "id") tag.id = std::string(sourceOf(value, text));
        else if (attribute == "type") tag.type = std::string(sourceOf(value, text));
        else if (attribute == "lang") tag.lang = std::string(sourceOf(value, text));
    }
    return tag;
}

/// Elements that carry an identity without an id; every other element needs one, and is otherwise only something to fold.
bool landmark(std::string_view name)
{
    return name == "head" || name == "body" || name == "header" || name == "nav" || name == "main" || name == "footer";
}

void projectHtml(TSParser*, const Tree& tree, std::string_view text, OutlineDetail detail, Outline& out)
{
    out.partial = damaged(tree);
    const auto lines = scan::splitViews(text);
    std::vector<OutlineNode> nodes;
    walk(tree, [&](TSNode node) {
        const auto kind = kindOf(node);
        const bool script = kind == "script_element", style = kind == "style_element";
        if (kind != "element" && !script && !style) return;
        auto start = ts_node_named_child(node, 0);
        if (kindOf(start) != "start_tag" && kindOf(start) != "self_closing_tag") return;
        const auto tag = readTag(start, text);
        if (script) embed(out, namedChild(node, "raw_text"), !tag.lang.empty() ? tag.lang : !tag.type.empty() ? lowered(tag.type) : "javascript", true);
        if (style) embed(out, namedChild(node, "raw_text"), !tag.lang.empty() ? tag.lang : !tag.type.empty() ? lowered(tag.type) : "text/css", true);
        if (tag.name == "html" && tag.id.empty()) return;   // the root element is the file itself
        const bool identity = script || style || !tag.id.empty() || landmark(tag.name);
        const int first = lineOf(ts_node_start_point(node)), last = endLine(node);
        if (!identity && (detail != OutlineDetail::foldTargets || last == first)) return;
        const auto end = namedChild(node, "end_tag");
        const int closer = ts_node_is_null(end) ? 0 : lineOf(ts_node_start_point(end));
        const int bodyFrom = closer > 0 ? std::min(endLine(start) + 1, closer) : 0;
        const std::string name = tag.id.empty() ? tag.name : tag.id;
        if (name.empty()) return;
        nodes.push_back({.kind = "element", .name = name, .qualifiedName = name, .first = first, .last = last, .nameLine = first,
                         .bodyFrom = bodyFrom, .bodyTo = bodyFrom ? closer : 0,
                         .signature = scan::signatureOf(lines[static_cast<std::size_t>(first - 1)]), .children = {}, .closer = closer, .separator = ""});
    });
    finish(out, std::move(nodes));
}

// ---- CSS -------------------------------------------------------------------------------------------------------------------------------------------------

void projectCss(TSParser*, const Tree& tree, std::string_view text, OutlineDetail, Outline& out)
{
    out.partial = damaged(tree);
    const auto lines = scan::splitViews(text);
    std::vector<OutlineNode> nodes;
    walk(tree, [&](TSNode node) {
        const auto kind = kindOf(node);
        const bool rule = kind == "rule_set";
        const bool group = kind == "media_statement" || kind == "supports_statement" || kind == "keyframes_statement" || kind == "at_rule";
        if (!rule && !group) return;
        auto body = namedChild(node, "block");
        if (ts_node_is_null(body)) body = namedChild(node, "keyframe_block_list");
        if (ts_node_is_null(body)) return;
        const auto header = sourceOf(node, text).substr(0, ts_node_start_byte(body) - ts_node_start_byte(node));
        std::string name;
        for (const char c : header) {   // one space for any run of blanks and newlines
            const bool blank = c == ' ' || c == '\t' || c == '\r' || c == '\n';
            if (!blank) name += c;
            else if (!name.empty() && name.back() != ' ') name += ' ';
        }
        if (!name.empty() && name.back() == ' ') name.pop_back();
        if (name.empty()) return;
        const int first = lineOf(ts_node_start_point(node)), last = endLine(node), closer = endLine(body);
        const int bodyFrom = std::min(lineOf(ts_node_start_point(body)) + 1, closer);
        nodes.push_back({.kind = rule ? "rule" : "namespace", .name = name, .qualifiedName = name, .first = first, .last = last, .nameLine = first,
                         .bodyFrom = bodyFrom, .bodyTo = closer,
                         .signature = scan::signatureOf(lines[static_cast<std::size_t>(first - 1)]), .children = {}, .closer = closer, .separator = ""});
    });
    finish(out, std::move(nodes));
}

// ---- JSON ------------------------------------------------------------------------------------------------------------------------------------------------

/// Data has no identity blocks, so a large file is not thousands of them: multi-line objects and arrays under a key are things to fold.
void projectJson(TSParser*, const Tree& tree, std::string_view text, OutlineDetail detail, Outline& out)
{
    out.partial = damaged(tree);
    if (detail != OutlineDetail::foldTargets) return;
    const auto lines = scan::splitViews(text);
    std::vector<OutlineNode> nodes;
    walk(tree, [&](TSNode node) {
        if (kindOf(node) != "pair") return;
        const auto value = field(node, "value");
        if (kindOf(value) != "object" && kindOf(value) != "array") return;
        const int first = lineOf(ts_node_start_point(node)), last = endLine(node);
        const std::string name(sourceOf(namedChild(field(node, "key"), "string_content"), text));
        if (last == first || name.empty()) return;
        nodes.push_back({.kind = "property", .name = name, .qualifiedName = name, .first = first, .last = last, .nameLine = first,
                         .bodyFrom = std::min(first + 1, last), .bodyTo = last,
                         .signature = scan::signatureOf(lines[static_cast<std::size_t>(first - 1)]), .children = {}, .closer = last, .separator = ""});
    });
    finish(out, std::move(nodes));
}

// ---- YAML, TOML and XML ----------------------------------------------------------------------------------------------------------------------------------

// Data, as JSON: no identity blocks, and what spans more than one line under a name is something to fold.

/// The last line of `node` that is its own: these grammars end a section after the blank lines that follow it, and after the comments that introduce
/// the next one (those indented no further than the section itself).
int writtenEnd(TSNode node, const std::vector<std::string_view>& lines)
{
    int last = std::min(endLine(node), static_cast<int>(lines.size()));
    const auto column = ts_node_start_point(node).column;
    while (last > lineOf(ts_node_start_point(node))) {
        const auto line = lines[static_cast<std::size_t>(last - 1)];
        const auto text = trimmedLine(line);
        if (!text.empty() && !(text.starts_with('#') && line.size() - text.size() <= column)) break;
        --last;
    }
    return last;
}

/// A name written as a value: without its quotes, and on one line.
std::string dataName(std::string_view text)
{
    if (text.size() >= 2 && (text.front() == '"' || text.front() == '\'') && text.back() == text.front()) text = text.substr(1, text.size() - 2);
    std::string out;
    for (const char c : text) {
        const bool blank = c == ' ' || c == '\t' || c == '\r' || c == '\n';
        if (!blank) out += c;
        else if (!out.empty() && out.back() != ' ') out += ' ';
    }
    if (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

/// A YAML scalar without the anchor or tag written before it.
std::string yamlName(TSNode node, std::string_view text)
{
    const auto count = kindOf(node) == "flow_node" ? ts_node_named_child_count(node) : 0;
    return dataName(sourceOf(count > 0 ? ts_node_named_child(node, count - 1) : node, text));
}

/// A TOML key as one dotted path, however its parts are quoted or spaced.
std::string tomlName(TSNode key, std::string_view text)
{
    if (kindOf(key) != "dotted_key") return dataName(sourceOf(key, text));
    std::string out;
    for (auto part = ts_node_named_child(key, 0); !ts_node_is_null(part); part = ts_node_next_named_sibling(part)) {
        if (!out.empty()) out += '.';
        out += tomlName(part, text);
    }
    return out;
}

void dataTarget(std::vector<OutlineNode>& nodes, std::string_view kind, std::string name, TSNode node, const std::vector<std::string_view>& lines)
{
    const int first = lineOf(ts_node_start_point(node)), last = writtenEnd(node, lines);
    if (last <= first || name.empty()) return;
    nodes.push_back({.kind = std::string(kind), .name = name, .qualifiedName = name, .first = first, .last = last, .nameLine = first,
                     .bodyFrom = first + 1, .bodyTo = last, .signature = scan::signatureOf(lines[static_cast<std::size_t>(first - 1)]),
                     .children = {}, .closer = last, .separator = ""});
}

/// A list entry that names itself, as a workflow's steps do: the value of its `name` or `id` key.
std::string itemName(TSNode item, std::string_view text)
{
    const auto mapping = namedChild(namedChild(item, "block_node"), "block_mapping");
    if (ts_node_is_null(mapping)) return {};
    for (auto pair = ts_node_named_child(mapping, 0); !ts_node_is_null(pair); pair = ts_node_next_named_sibling(pair)) {
        const auto key = sourceOf(field(pair, "key"), text);
        const auto value = field(pair, "value");
        if ((key == "name" || key == "id") && kindOf(value) == "flow_node") return yamlName(value, text);
    }
    return {};
}

void projectYaml(TSParser*, const Tree& tree, std::string_view text, OutlineDetail detail, Outline& out)
{
    out.partial = damaged(tree);
    if (detail != OutlineDetail::foldTargets) return;
    const auto lines = scan::splitViews(text);
    std::vector<OutlineNode> nodes;
    walk(tree, [&](TSNode node) {
        const auto kind = kindOf(node);
        if (kind == "block_mapping_pair" && kindOf(field(node, "value")) == "block_node")
            dataTarget(nodes, "property", yamlName(field(node, "key"), text), node, lines);
        else if (kind == "block_sequence_item")
            dataTarget(nodes, "property", itemName(node, text), node, lines);
    });
    finish(out, std::move(nodes));
}

void projectToml(TSParser*, const Tree& tree, std::string_view text, OutlineDetail detail, Outline& out)
{
    out.partial = damaged(tree);
    if (detail != OutlineDetail::foldTargets) return;
    const auto lines = scan::splitViews(text);
    std::vector<OutlineNode> nodes;
    walk(tree, [&](TSNode node) {
        const auto kind = kindOf(node);
        if (kind != "table" && kind != "table_array_element" && kind != "pair") return;
        // The key is the first named child: bare, quoted or dotted.
        dataTarget(nodes, "property", tomlName(ts_node_named_child(node, 0), text), node, lines);
    });
    finish(out, std::move(nodes));
}

/// An element below the root, named by its `id` or `name` attribute and else by its tag.
void projectXml(TSParser*, const Tree& tree, std::string_view text, OutlineDetail detail, Outline& out)
{
    out.partial = damaged(tree);
    if (detail != OutlineDetail::foldTargets) return;
    const auto lines = scan::splitViews(text);
    const auto root = ts_node_child_by_field_name(ts_tree_root_node(tree.get()), "root", 4);
    std::vector<OutlineNode> nodes;
    walk(tree, [&](TSNode node) {
        if (kindOf(node) != "element" || (!ts_node_is_null(root) && ts_node_eq(node, root))) return;
        auto tag = namedChild(node, "STag");
        if (ts_node_is_null(tag)) tag = namedChild(node, "EmptyElemTag");
        std::string name(sourceOf(namedChild(tag, "Name"), text));
        if (ts_node_is_null(tag)) return;
        for (auto child = ts_node_named_child(tag, 0); !ts_node_is_null(child); child = ts_node_next_named_sibling(child)) {
            if (kindOf(child) != "Attribute") continue;
            const auto attribute = sourceOf(namedChild(child, "Name"), text);
            if (attribute != "id" && attribute != "name") continue;
            auto value = dataName(sourceOf(namedChild(child, "AttValue"), text));
            if (value.empty()) continue;   // `id=""` names nothing: the tag does
            name = std::move(value);
            break;
        }
        dataTarget(nodes, "element", std::move(name), node, lines);
    });
    finish(out, std::move(nodes));
}

// ---- Markdown --------------------------------------------------------------------------------------------------------------------------------------------

struct Heading
{
    int level, line;
    std::string title, signature;
};

std::string_view trimmed(std::string_view text)
{
    const auto from = text.find_first_not_of(" \t\r\n");
    return from == text.npos ? std::string_view{} : text.substr(from, text.find_last_not_of(" \t\r\n") - from + 1);
}

/// A section runs to the next heading: of any level for identity blocks, of its own level or higher for nested fold targets.
void projectMarkdown(TSParser*, const Tree& tree, std::string_view text, OutlineDetail detail, Outline& out)
{
    const bool nested = detail == OutlineDetail::foldTargets;
    const auto lines = scan::splitViews(text);
    std::vector<Heading> headings;
    std::vector<OutlineNode> code;
    walk(tree, [&](TSNode node) {
        const auto kind = kindOf(node);
        if (kind == "minus_metadata") embed(out, node, "yaml", false);
        if (kind == "plus_metadata") embed(out, node, "toml", false);
        if (kind == "fenced_code_block") {
            const auto content = namedChild(node, "code_fence_content");
            const auto info = namedChild(node, "info_string");
            embed(out, content, std::string(trimmed(sourceOf(info, text))), false, "block_continuation");
            const int first = lineOf(ts_node_start_point(node)), last = endLine(node);
            int delimiters = 0;   // the opening one and, unless the fence runs off the end, the closing one
            for (auto child = ts_node_named_child(node, 0); !ts_node_is_null(child); child = ts_node_next_named_sibling(child))
                if (kindOf(child) == "fenced_code_block_delimiter") ++delimiters;
            const bool closed = delimiters > 1;
            if (!closed) out.partial = true;
            if (nested && last > first + 1)
                code.push_back({.kind = "code", .name = "code", .qualifiedName = "code", .first = first, .last = last, .nameLine = first,
                                .bodyFrom = first + 1, .bodyTo = last, .signature = scan::signatureOf(lines[static_cast<std::size_t>(first - 1)]),
                                .children = {}, .closer = closed ? last : 0, .separator = ""});
            return;
        }
        const bool atx = kind == "atx_heading";
        if (!atx && kind != "setext_heading") return;
        // A heading quoted or listed does not open a section of the file. The grammar nests sections inside a quote or an item, so every holder is asked.
        for (auto owner = ts_node_parent(node); !ts_node_is_null(owner); owner = ts_node_parent(owner))
            if (kindOf(owner) != "section" && kindOf(owner) != "document") return;
        const int line = lineOf(ts_node_start_point(node));
        const auto source = trimmed(lines[static_cast<std::size_t>(line - 1)]);
        int level = 0;
        std::string_view title = source;
        if (atx) {
            while (level < static_cast<int>(source.size()) && source[static_cast<std::size_t>(level)] == '#') ++level;
            title = trimmed(source.substr(static_cast<std::size_t>(level)));
            const auto tail = title.find_last_not_of('#');   // a closing run of `#`, set off by a space
            if (tail != title.npos && tail + 1 < title.size() && (title[tail] == ' ' || title[tail] == '\t')) title = trimmed(title.substr(0, tail + 1));
        } else {
            level = ts_node_is_null(namedChild(node, "setext_h1_underline")) ? 2 : 1;
        }
        if (title.empty()) return;
        headings.push_back({level, line, std::string(title), scan::collapse(source.substr(atx ? static_cast<std::size_t>(level) : 0))});
    });

    const int end = static_cast<int>(lines.size());
    std::vector<OutlineNode> sections;
    for (std::size_t i = 0; i < headings.size(); ++i) {
        const auto& h = headings[i];
        int last = end;
        for (std::size_t j = i + 1; j < headings.size(); ++j)
            if (!nested || headings[j].level <= h.level) {
                last = headings[j].line - 1;
                break;
            }
        sections.push_back({.kind = "heading", .name = h.title, .qualifiedName = h.title, .first = h.line, .last = last, .nameLine = h.line,
                            .bodyFrom = nested ? 0 : h.line, .bodyTo = last, .signature = h.signature, .children = {}, .separator = "", .wholeLines = true});
    }
    std::vector<OutlineNode> all;
    std::ranges::merge(sections, code, std::back_inserter(all), {}, &OutlineNode::first, &OutlineNode::first);
    finish(out, std::move(all));
}

}  // namespace

const OutlineProvider& detail::treeSitterHtmlProvider()
{
    static const syntax::Provider provider({"treesitter-html@1", tree_sitter_html, projectHtml, false, {syntax::kinds::kElement, {}}});
    return provider;
}

const OutlineProvider& detail::treeSitterCssProvider()
{
    static const syntax::Provider provider({"treesitter-css@1", tree_sitter_css, projectCss, false, {syntax::kinds::kStyle, {}}});
    return provider;
}

const OutlineProvider& detail::treeSitterJsonProvider()
{
    static const syntax::Provider provider({"treesitter-json@1", tree_sitter_json, projectJson, false, {{}, syntax::kinds::kProperty}});
    return provider;
}

const OutlineProvider& detail::treeSitterYamlProvider()
{
    static const syntax::Provider provider({"treesitter-yaml@1", tree_sitter_yaml, projectYaml, false, {{}, syntax::kinds::kProperty}});
    return provider;
}

const OutlineProvider& detail::treeSitterTomlProvider()
{
    static const syntax::Provider provider({"treesitter-toml@1", tree_sitter_toml, projectToml, false, {{}, syntax::kinds::kProperty}});
    return provider;
}

const OutlineProvider& detail::treeSitterXmlProvider()
{
    static const syntax::Provider provider({"treesitter-xml@1", tree_sitter_xml, projectXml, false, {{}, syntax::kinds::kElement}});
    return provider;
}

const OutlineProvider& detail::treeSitterMarkdownProvider()
{
    static const syntax::Provider provider({"treesitter-markdown@2", tree_sitter_markdown, projectMarkdown, false, {syntax::kinds::kHeading, {}}});
    return provider;
}

}  // namespace sub0canvas
