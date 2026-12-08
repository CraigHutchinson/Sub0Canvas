#include "sub0canvas/names.hpp"

#include "scan.hpp"

#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <iterator>
#include <map>
#include <utility>

namespace sub0canvas {
namespace {

constexpr int kEmbeddingDepth = 3;

/// What was found in one text, or in a stretch of it written in another language, with lines numbered in the whole file.
struct Reading
{
    std::vector<Declaration> declarations;
    std::vector<NameUse> uses;
    std::string unread;
};

bool declares(std::string_view kind)
{
    const auto kinds = {"function", "method", "class", "struct", "union", "enum", "interface", "trait", "type", "declaration"};
    return std::ranges::any_of(kinds, [kind](std::string_view k) { return k == kind; });
}

/// A Rust `impl` and a Swift `extension` are outlined as the type they add to, which they use rather than declare.
bool reopens(const OutlineNode& node, std::string_view language)
{
    if (node.kind != "class") return false;
    const std::string signature = " " + node.signature;
    return (language == "rust" && (signature.contains(" impl ") || signature.contains(" impl<"))) ||
           (language == "swift" && signature.contains(" extension "));
}

/// A written scope without its `<...>` arguments and the `::` left before them.
std::string unargued(std::string_view scope)
{
    std::string out;
    int depth = 0;
    for (const char c : scope) {
        if (c == '<') ++depth;
        else if (c == '>' && depth > 0) --depth;
        else if (depth == 0) out += c;
    }
    while (!out.empty() && (out.back() == ':' || out.back() == ' ')) out.pop_back();
    return out;
}

bool sameName(std::string_view a, std::string_view b, bool foldCase)
{
    return a.size() == b.size() && std::ranges::equal(a, b, [foldCase](char x, char y) {
        if (!foldCase) return x == y;
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

bool holds(std::string_view text, std::string_view name, bool foldCase)
{
    if (!foldCase) return text.contains(name);
    return !std::ranges::search(text, name, [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    }).empty();
}

/// A comment line without what marks it as one.
std::string_view uncommented(std::string_view line)
{
    const auto trim = [&](std::string_view marks) {
        while (!line.empty() && marks.contains(line.front())) line.remove_prefix(1);
        while (!line.empty() && marks.contains(line.back())) line.remove_suffix(1);
    };
    trim(" \t\r");
    if (line.starts_with("<!--")) line.remove_prefix(4);
    if (line.ends_with("-->")) line.remove_suffix(3);
    if (line.ends_with("*/")) line.remove_suffix(2);
    trim(" \t");
    while (!line.empty() && (line.front() == '/' || line.front() == '*' || line.front() == '#' || line.front() == '!')) line.remove_prefix(1);
    trim(" \t\"'");
    return line;
}

/// The first line that says something in the comment above a declaration (decorators and the like may stand between), or in its docstring.
std::string summaryOf(const OutlineNode& node, const SyntaxNames& names, const std::vector<std::string_view>& lines)
{
    const auto at = [](const std::vector<std::pair<int, int>>& spans, int line) {   // spans are in file order
        const auto after = std::ranges::upper_bound(spans, line, {}, &std::pair<int, int>::first);
        return after != spans.begin() && line <= std::prev(after)->second ? &*std::prev(after) : nullptr;
    };
    const auto firstWords = [&](int from, int to) {
        for (int line = from; line <= to && line <= static_cast<int>(lines.size()); ++line)
            if (const auto words = uncommented(lines[static_cast<std::size_t>(line - 1)]); !words.empty()) return std::string(words);
        return std::string{};
    };
    int from = 0, to = 0;
    for (int line = node.nameLine - 1; line >= 1;) {
        if (const auto* comment = at(names.comments, line)) {
            from = comment->first;
            to = std::max(to, comment->second);
            line = comment->first - 1;
        } else if (!to && line >= node.first) {
            --line;
        } else {
            break;
        }
    }
    if (from) return firstWords(from, to);
    // The docstring is the first statement of the body, which the signature runs up to.
    const auto doc = std::ranges::upper_bound(names.docstrings, node.nameLine, {}, &std::pair<int, int>::first);
    if (doc != names.docstrings.end() && doc->first <= std::max(node.bodyFrom, node.nameLine + 1)) return firstWords(doc->first, doc->second);
    return {};
}

void read(const Languages& languages, const OutlineProvider& provider, std::string_view language, std::string_view text, std::string_view name,
          int depth, Reading& out)
{
    const auto outline = provider.outline(text, OutlineDetail::foldTargets);
    const bool foldCase = language == "cmake" || language == "powershell";
    SyntaxNames names;
    if (!provider.names(text, name, names)) {
        if (name.empty() || holds(text, name, foldCase)) out.unread = "no grammar reads this " + std::string(language);
        return;
    }
    if (outline.partial) out.unread = "the grammar could not read all of it";
    const auto lines = scan::splitViews(text);

    struct Own { const OutlineNode* node; bool reported; };
    std::vector<Own> own;   // in source order, a holder before what it holds
    const auto gather = [&](const auto& self, const std::vector<OutlineNode>& nodes) -> void {
        for (const auto& node : nodes) {
            if (declares(node.kind) && !node.name.empty()) {
                const bool adds = reopens(node, language);
                own.push_back({&node, adds});
                if (!adds)
                    out.declarations.push_back({node.kind, node.name, node.qualifiedName, node.signature, summaryOf(node, names, lines), node.first,
                                                node.last, node.nameLine});
            }
            self(self, node.children);
        }
    };
    gather(gather, outline.nodes);

    // Uses and declarations are both swept in line order.
    std::ranges::stable_sort(names.uses, [](const NameUse& a, const NameUse& b) { return a.line != b.line ? a.line < b.line : a.column < b.column; });
    std::multimap<int, Own*> declared;
    for (auto& o : own)
        if (!o.reported && sameName(o.node->name, name, foldCase)) declared.emplace(o.node->nameLine, &o);
    std::vector<const OutlineNode*> holders;
    std::size_t next = 0;
    for (auto& use : names.uses) {
        // The first time a declaration writes its own name is the declaration, not a use of it.
        if (const auto declaration = declared.find(use.line); declaration != declared.end() && use.kind != NameUse::Kind::import) {
            declared.erase(declaration);
            continue;
        }
        for (; next < own.size() && own[next].node->first <= use.line; ++next) {
            while (!holders.empty() && holders.back()->last < own[next].node->first) holders.pop_back();
            holders.push_back(own[next].node);
        }
        while (!holders.empty() && holders.back()->last < use.line) holders.pop_back();
        if (!holders.empty()) use.within = holders.back()->qualifiedName;
        out.uses.push_back(std::move(use));
    }

    if (depth >= kEmbeddingDepth) return;
    for (const auto& region : outline.embedded) {
        std::string body;
        std::vector<int> lineOf, columnOf;   // where in the file each line of the body starts
        std::size_t counted = 0;
        int line = 1;
        bool opensLine = true;
        for (const auto& range : region.ranges) {
            if (range.from < counted || range.to < range.from || range.to > text.size()) break;
            line += static_cast<int>(std::ranges::count(text.substr(counted, range.from - counted), '\n'));
            auto column = range.from - (range.from == 0 ? 0 : text.rfind('\n', range.from - 1) + 1);
            for (const char c : text.substr(range.from, range.to - range.from)) {
                if (opensLine) {
                    lineOf.push_back(line);
                    columnOf.push_back(static_cast<int>(column));
                }
                column = c == '\n' ? 0 : column + 1;
                opensLine = c == '\n';
                if (opensLine) ++line;
                body += c;
            }
            counted = range.to;
        }
        if (body.empty()) continue;
        const auto inner = languages.detectRegion(region.hint, body);
        const auto* reader = languages.provider(inner);
        if (!reader) {
            if (!name.empty() && holds(body, name, false)) out.unread = "no grammar reads a stretch of it";
            continue;
        }
        Reading found;
        read(languages, *reader, inner, body, name, depth + 1, found);
        const auto mapped = [&](int at) { return at >= 1 && at <= static_cast<int>(lineOf.size()) ? lineOf[static_cast<std::size_t>(at - 1)] : 0; };
        for (auto& declaration : found.declarations) {
            declaration.first = mapped(declaration.first);
            declaration.last = mapped(declaration.last);
            declaration.nameLine = mapped(declaration.nameLine);
            out.declarations.push_back(std::move(declaration));
        }
        for (auto& use : found.uses) {
            if (use.line >= 1 && use.line <= static_cast<int>(columnOf.size())) use.column += columnOf[static_cast<std::size_t>(use.line - 1)];
            use.line = mapped(use.line);
            out.uses.push_back(std::move(use));
        }
        if (!found.unread.empty()) out.unread = std::move(found.unread);
    }
}

Reading readFile(std::string_view path, std::string_view text, std::string_view name)
{
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    Reading out;
    const auto& languages = defaultLanguages();
    const auto language = languages.detect(path, text);
    if (const auto* provider = languages.provider(language)) read(languages, *provider, language, text, name, 0, out);
    else out.unread = "no grammar reads this file";
    std::ranges::stable_sort(out.declarations, {}, &Declaration::first);
    std::ranges::stable_sort(out.uses, [](const NameUse& a, const NameUse& b) { return a.line != b.line ? a.line < b.line : a.column < b.column; });
    return out;
}

}  // namespace

std::vector<Declaration> declarationsOf(std::string_view path, std::string_view text)
{
    return readFile(path, text, {}).declarations;
}

NameUses usesOf(std::string_view path, std::string_view text, std::string_view name)
{
    // The last part is the name; what is written before it is its scope.
    std::string_view scope;
    const auto symbol = name.find("operator");   // what follows may be `.`, `/` or `<`
    for (const std::string_view separator : {"::", ".", "/"})
        if (const auto at = name.substr(0, symbol).rfind(separator); at != std::string_view::npos) {
            scope = name.substr(0, at);
            name.remove_prefix(at + separator.size());
            break;
        }
    if (name.empty()) return {};
    const auto& languages = defaultLanguages();
    const auto language = languages.detect(path, text);
    // A name that is not written cannot be used. `operator +` and `~ A` may be spaced, so those are looked for by their first word.
    const auto written = name.starts_with("operator") ? std::string_view("operator") : name.starts_with("~") ? name.substr(1) : name;
    if (!holds(text, written, language == "cmake" || language == "powershell")) return {};
    auto found = readFile(path, text, name);
    const auto last = [](std::string_view path) {
        std::string whole = unargued(path);
        if (const auto tail = whole.find_last_of(":./"); tail != std::string::npos) whole.erase(0, tail + 1);
        return whole;
    };
    if (const auto wanted = last(scope); !wanted.empty())
        std::erase_if(found.uses, [&](const NameUse& use) { return use.scoped && last(use.qualifier) != wanted; });
    return {std::move(found.uses), std::move(found.unread)};
}

std::string_view useKindName(NameUse::Kind kind)
{
    switch (kind) {
        case NameUse::Kind::call: return "call";
        case NameUse::Kind::type: return "type";
        case NameUse::Kind::import: return "import";
        case NameUse::Kind::reference: break;
    }
    return "reference";
}

}  // namespace sub0canvas
