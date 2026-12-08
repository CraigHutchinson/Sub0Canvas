#include "sub0canvas/names.hpp"

#include "scan.hpp"

#include <algorithm>
#include <cctype>
#include <initializer_list>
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
    const auto at = [](const std::vector<std::pair<int, int>>& spans, int line) {
        const auto found = std::ranges::find_if(spans, [line](const auto& s) { return line >= s.first && line <= s.second; });
        return found == spans.end() ? nullptr : &*found;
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
    for (const auto& [start, end] : names.docstrings)   // the first statement of the body, which the signature runs up to
        if (start > node.nameLine && start <= std::max(node.bodyFrom, node.nameLine + 1)) return firstWords(start, end);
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

    struct Own { const OutlineNode* node; bool reported = false; };
    std::vector<Own> own;
    const auto gather = [&](const auto& self, const std::vector<OutlineNode>& nodes) -> void {
        for (const auto& node : nodes) {
            if (declares(node.kind) && !node.name.empty()) {
                own.push_back({&node});
                out.declarations.push_back({node.kind, node.name, node.qualifiedName, node.signature, summaryOf(node, names, lines), node.first,
                                            node.last, node.nameLine});
            }
            self(self, node.children);
        }
    };
    gather(gather, outline.nodes);

    for (auto& use : names.uses) {
        // The first time a declaration writes its own name is the declaration, not a use of it.
        const auto declaration = std::ranges::find_if(own, [&](const Own& o) {
            return !o.reported && o.node->nameLine == use.line && sameName(o.node->name, name, foldCase);
        });
        if (declaration != own.end() && use.kind != NameUse::Kind::import) {
            declaration->reported = true;
            continue;
        }
        const Own* holder = nullptr;
        for (const auto& o : own)
            if (use.line >= o.node->first && use.line <= o.node->last &&
                (!holder || o.node->last - o.node->first <= holder->node->last - holder->node->first))
                holder = &o;
        if (holder) use.within = holder->node->qualifiedName;
        out.uses.push_back(std::move(use));
    }

    if (depth >= kEmbeddingDepth) return;
    for (const auto& region : outline.embedded) {
        std::string body;
        std::vector<int> lineOf;
        std::size_t counted = 0;
        int line = 1;
        bool opensLine = true;
        for (const auto& range : region.ranges) {
            if (range.from < counted || range.to < range.from || range.to > text.size()) break;
            line += static_cast<int>(std::ranges::count(text.substr(counted, range.from - counted), '\n'));
            for (const char c : text.substr(range.from, range.to - range.from)) {
                if (opensLine) lineOf.push_back(line);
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
    for (const std::string_view separator : {"::", ".", "/"})
        if (const auto at = name.rfind(separator); at != std::string_view::npos) {
            scope = name.substr(0, at);
            name.remove_prefix(at + separator.size());
        }
    if (name.empty()) return {};
    const auto& languages = defaultLanguages();
    const auto language = languages.detect(path, text);
    if (!holds(text, name, language == "cmake" || language == "powershell")) return {};   // the name is not written, so nothing can use it
    auto found = readFile(path, text, name);
    if (const auto tail = scope.find_last_of(":./"); tail != std::string_view::npos) scope.remove_prefix(tail + 1);
    if (!scope.empty())
        std::erase_if(found.uses, [scope](const NameUse& use) {
            if (!use.scoped) return false;
            std::string_view written = use.qualifier;
            if (const auto tail = written.find_last_of(':'); tail != std::string_view::npos) written.remove_prefix(tail + 1);
            return written != scope;
        });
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
