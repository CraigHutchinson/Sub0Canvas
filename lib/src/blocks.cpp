#include "sub0canvas/blocks.hpp"

#include <cstdint>
#include <limits>
#include <algorithm>
#include <iterator>
#include <cctype>
#include <set>

#include "outline_targets.hpp"
#include "scan.hpp"
#include "content_signs.hpp"
#include "treesitter_engine.hpp"

namespace sub0canvas {

namespace {

using View = std::string_view;

struct BuiltinExtension { View extension, language; };

// The hint only; content signs may overrule it (docs/clean/block-discovery/spec.md section 3). `.h` starts as C++: C++ headers do not parse as C, and the C++ grammar
// reads C declarations. Matching is case-sensitive, so `.C` and `.H` are listed.
constexpr BuiltinExtension kBuiltinExtensions[] = {
    {".py", "python"}, {".cmake", "cmake"}, {".md", "markdown"}, {".markdown", "markdown"}, {".c", "c"},
    {".cc", "cpp"}, {".cpp", "cpp"}, {".cxx", "cpp"}, {".c++", "cpp"}, {".cp", "cpp"}, {".C", "cpp"},
    {".h", "cpp"}, {".hh", "cpp"}, {".hpp", "cpp"}, {".hxx", "cpp"}, {".h++", "cpp"}, {".H", "cpp"},
    {".inl", "cpp"}, {".ipp", "cpp"}, {".tpp", "cpp"}, {".tcc", "cpp"}, {".txx", "cpp"},
    {".ixx", "cpp"}, {".cppm", "cpp"}, {".ccm", "cpp"}, {".cxxm", "cpp"}, {".c++m", "cpp"}, {".mpp", "cpp"},
    {".ino", "cpp"}, {".cu", "cuda"}, {".cuh", "cuda"},
    {".cs", "csharp"}, {".java", "java"}, {".js", "javascript"}, {".mjs", "javascript"}, {".cjs", "javascript"}, {".jsx", "javascript"},
    {".ts", "typescript"}, {".mts", "typescript"}, {".cts", "typescript"}, {".tsx", "tsx"}, {".go", "go"}, {".rs", "rust"}, {".m", "objective-c"}, {".mm", "objective-c"},
    {".swift", "swift"}, {".kt", "kotlin"}, {".kts", "kotlin"},
    {".html", "html"}, {".htm", "html"}, {".xhtml", "html"}, {".css", "css"}, {".json", "json"},
    {".yaml", "yaml"}, {".yml", "yaml"}, {".toml", "toml"}, {".sh", "bash"}, {".bash", "bash"},
    {".ps1", "powershell"}, {".psm1", "powershell"}, {".psd1", "powershell"},
    {".xml", "xml"}, {".xsd", "xml"}, {".xsl", "xml"}, {".xslt", "xml"}, {".xaml", "xml"}, {".svg", "xml"}, {".csproj", "xml"}, {".vcxproj", "xml"},
    {".props", "xml"}, {".targets", "xml"},
};

struct BuiltinAlias { View hint, extension; };

// Hints that are not their own extension: media types, `type` words and the long names fences use.
constexpr BuiltinAlias kBuiltinAliases[] = {
    {"javascript", ".js"}, {"module", ".js"}, {"node", ".js"}, {"text/javascript", ".js"}, {"application/javascript", ".js"},
    {"importmap", ".json"}, {"speculationrules", ".json"}, {"application/json", ".json"}, {"application/ld+json", ".json"}, {"jsonc", ".json"},
    {"text/css", ".css"}, {"text/html", ".html"}, {"text/template", ".html"}, {"python", ".py"}, {"python3", ".py"}, {"c++", ".cpp"},
    {"cuda", ".cu"}, {"csharp", ".cs"}, {"c#", ".cs"}, {"typescript", ".ts"}, {"rust", ".rs"}, {"golang", ".go"}, {"kotlin", ".kt"},
    {"objective-c", ".m"}, {"markdown", ".md"},
    {"shell", ".sh"}, {"powershell", ".ps1"}, {"pwsh", ".ps1"},
};

struct BuiltinSign { View extension, language, pattern; };

// In priority order within an extension. The C++ signs are syntax C does not have; `extern "C"` is deliberately not one.
#define SUB0CANVAS_CPP_SIGNS(extension) \
    {extension, "cpp", "namespace $id {|::"}, {extension, "cpp", "namespace {"}, \
    {extension, "cpp", "template < typename|class|>|int|bool|auto|unsigned|size_t|std"}, \
    {extension, "cpp", "class $id {|:|final"}, {extension, "cpp", "class $id $id {|:|final"}, \
    {extension, "cpp", "struct $id : public|protected|private|virtual"}, {extension, "cpp", "static_cast|reinterpret_cast|const_cast|dynamic_cast <"}, \
    {extension, "cpp", "$id :: $id|~"}, {extension, "cpp", "{|;|} public|private|protected :"}, \
    {extension, "cpp", "using namespace $id"}, {extension, "cpp", "=|return new $id (|[|{|;|::|<"}, \
    {extension, "cpp", "# include < algorithm|array|atomic|chrono|cstddef|cstdint|cstdio|cstdlib|cstring|functional|iostream|map|memory|mutex|optional|" \
                       "set|span|string|string_view|thread|tuple|type_traits|unordered_map|unordered_set|utility|variant|vector >"}

#define SUB0CANVAS_C_KEYWORD_NAMES "new|class|delete|template|namespace|this|typename|private|public|protected"
#define SUB0CANVAS_C_TYPES "int|char|void|long|short|float|double|unsigned|size_t"

constexpr BuiltinSign kBuiltinSigns[] = {
    {".h", "objective-c", "^ @ interface|protocol|implementation|class"},
    SUB0CANVAS_CPP_SIGNS(".h"),
    {".h", "c", SUB0CANVAS_C_TYPES " " SUB0CANVAS_C_KEYWORD_NAMES " ;|,|)|=|["},
    {".h", "c", SUB0CANVAS_C_TYPES " * " SUB0CANVAS_C_KEYWORD_NAMES " ;|,|)|=|["},
    SUB0CANVAS_CPP_SIGNS(".c"),
    SUB0CANVAS_CPP_SIGNS(""),   // a file with no extension, when it also has an include or `#pragma once`
};

#undef SUB0CANVAS_C_TYPES
#undef SUB0CANVAS_C_KEYWORD_NAMES
#undef SUB0CANVAS_CPP_SIGNS

/// A file with no hint, judged by its head: markup and JSON by their opening, C++ by an include or `#pragma once` plus a C++ sign.
std::string sniff(View text)
{
    // An editor's mode line, as extensionless C++ library headers write it.
    const View firstLine = text.substr(0, text.find('\n'));
    if (firstLine.contains("-*- C++ -*-") || firstLine.contains("-*- mode: c++")) return "cpp";
    auto from = text.find_first_not_of(" \t\r\n");
    while (from != View::npos && text.substr(from).starts_with("<!--")) {
        const auto end = text.find("-->", from + 4);
        from = end == View::npos ? View::npos : text.find_first_not_of(" \t\r\n", end + 3);
    }
    if (from == View::npos) return {};
    const View head = text.substr(from, 64);
    const auto opens = [&](View word) {
        return head.size() >= word.size() &&
               std::ranges::equal(head.substr(0, word.size()), word, {}, [](unsigned char c) { return std::tolower(c); });
    };
    if (opens("<!doctype html") || opens("<html")) return "html";
    if (opens("<?xml")) return "xml";
    if (head.front() == '{' || head.front() == '[') {
        const auto next = head.find_first_not_of("{[ \t\r\n", 1);
        if (next != View::npos && head[next] == '"') return "json";
    }
    return {};
}

bool preprocessed(View text)
{
    static const detail::Sign include = detail::parseSign("^ # include|pragma");
    return detail::firstSign(text, {&include}) == 0;
}

const OutlineProvider* builtinProvider(View language)
{
    if (language == "python") return &detail::treeSitterPythonProvider();
    if (language == "cmake") return &detail::treeSitterCMakeProvider();
    if (language == "c") return &detail::treeSitterCProvider();
    if (language == "cpp" || language == "cuda") return &detail::treeSitterCppProvider();   // a CUDA kernel launch is damage inside a body only
    if (language == "javascript") return &detail::treeSitterJavaScriptProvider();
    if (language == "html") return &detail::treeSitterHtmlProvider();
    if (language == "css") return &detail::treeSitterCssProvider();
    if (language == "json") return &detail::treeSitterJsonProvider();
    if (language == "yaml") return &detail::treeSitterYamlProvider();
    if (language == "toml") return &detail::treeSitterTomlProvider();
    if (language == "xml") return &detail::treeSitterXmlProvider();
    if (language == "bash") return &detail::treeSitterBashProvider();
    if (language == "powershell") return &detail::treeSitterPowerShellProvider();
    if (language == "markdown") return &detail::treeSitterMarkdownProvider();
    if (language == "typescript") return &detail::treeSitterTypeScriptProvider();
    if (language == "tsx") return &detail::treeSitterTsxProvider();
    if (language == "go") return &detail::treeSitterGoProvider();
    if (language == "rust") return &detail::treeSitterRustProvider();
    if (language == "java") return &detail::treeSitterJavaProvider();
    if (language == "csharp") return &detail::treeSitterCSharpProvider();
    if (language == "kotlin") return &detail::treeSitterKotlinProvider();
    if (language == "swift") return &detail::treeSitterSwiftProvider();
    if (language == "objective-c") return &detail::treeSitterObjCProvider();
    return nullptr;
}

bool endsWith(std::string_view s, std::string_view suffix) { return s.size() > suffix.size() && s.substr(s.size() - suffix.size()) == suffix; }

std::string lastComponent(const std::string& s) { return s.substr(s.find_last_of('/') == std::string::npos ? 0 : s.find_last_of('/') + 1); }

/// The interpreter a `#!` line names: `#!/usr/bin/env python3` and `#!/usr/bin/python` both give "python".
std::string interpreterOf(std::string_view shebang)
{
    std::string_view rest = shebang.substr(2);
    std::size_t pos = 0;
    const auto next = [&] {
        while (pos < rest.size() && std::isspace(static_cast<unsigned char>(rest[pos]))) ++pos;
        const auto b = pos;
        while (pos < rest.size() && !std::isspace(static_cast<unsigned char>(rest[pos]))) ++pos;
        return std::string(rest.substr(b, pos - b));
    };
    std::string word = lastComponent(next());
    if (word == "env") {
        do word = next();
        while (word.starts_with('-') || word.contains('='));   // `env -S python3 -u`, `env LANG=C perl`: options and settings come first
        word = lastComponent(word);
    }
    while (!word.empty() && (std::isdigit(static_cast<unsigned char>(word.back())) || word.back() == '.')) word.pop_back();   // python3.12 -> python
    return word;
}

}  // namespace

// ---- the registry -------------------------------------------------------------------------------------------------------------------------------------

void Languages::add(std::string language, std::shared_ptr<const OutlineProvider> provider, int priority)
{
    entries_.push_back({std::move(language), std::move(provider), priority});
}

void Languages::detects(const std::string& language, std::vector<std::string> extensions, std::vector<std::string> filenames, std::vector<std::string> interpreters)
{
    detects_.push_back({language, std::move(extensions), std::move(filenames), std::move(interpreters)});
}

void Languages::sign(std::string extension, std::string language, std::string_view pattern)
{
    signs_.push_back({std::move(extension), std::move(language), std::string(pattern)});
}

std::string Languages::detect(std::string_view path, std::string_view text) const
{
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    const auto slash = path.find_last_of("/\\");
    const std::string_view file = slash == std::string_view::npos ? path : path.substr(slash + 1);
    for (const auto& d : detects_)
        if (std::ranges::find(d.filenames, file) != d.filenames.end()) return d.language;
    if (builtins_ && file == "CMakeLists.txt") return "cmake";

    const auto dot = file.rfind('.');
    const std::string_view extension = dot != View::npos && dot > 0 ? file.substr(dot) : std::string_view{};
    std::string hint;
    for (const auto& d : detects_) {
        if (std::ranges::any_of(d.extensions, [&](const std::string& e) { return endsWith(file, e); })) {
            hint = d.language;
            break;
        }
    }
    if (hint.empty() && builtins_ && !extension.empty())
        for (const auto& ext : kBuiltinExtensions)
            if (ext.extension == extension) {
                hint = ext.language;
                break;
            }
    if (hint.empty() && text.starts_with("#!")) {
        const std::string word = interpreterOf(text.substr(0, text.find('\n')));
        if (builtins_ && word == "python") return word;
        if (builtins_ && word == "node") return "javascript";
        if (builtins_ && (word == "sh" || word == "bash")) return "bash";
        if (builtins_ && word == "pwsh") return "powershell";
        for (const auto& d : detects_)
            if (std::ranges::find(d.interpreters, word) != d.interpreters.end()) return d.language;
        return {};
    }
    if (text.empty()) return hint;
    if (hint.empty()) {
        if (auto sniffed = sniff(text); builtins_ && !sniffed.empty()) return sniffed;
        // Prose and logs can quote `a::b`, so only an extensionless file that reads as preprocessed source is searched.
        if (!extension.empty() || file.starts_with('.') || !preprocessed(text)) return {};
    }

    // The content decides: this registry's signs for the extension first, then the built-in ones, in one pass over the text.
    std::vector<detail::Sign> parsed;
    std::vector<View> languages;
    for (const auto& s : signs_)
        if (s.extension == extension) {
            parsed.push_back(detail::parseSign(s.pattern));
            languages.push_back(s.language);
        }
    std::vector<const detail::Sign*> signs;
    for (const auto& s : parsed) signs.push_back(&s);
    if (builtins_) {
        static const auto builtin = [] {
            std::array<detail::Sign, std::size(kBuiltinSigns)> out;
            for (std::size_t i = 0; i < out.size(); ++i) out[i] = detail::parseSign(kBuiltinSigns[i].pattern);
            return out;
        }();
        for (std::size_t i = 0; i < builtin.size(); ++i)
            if (kBuiltinSigns[i].extension == extension) {
                signs.push_back(&builtin[i]);
                languages.push_back(kBuiltinSigns[i].language);
            }
    }
    const auto found = detail::firstSign(text, signs);
    return found < signs.size() ? std::string(languages[found]) : hint;
}

void Languages::alias(std::string hint, std::string extension) { aliases_.emplace_back(std::move(hint), std::move(extension)); }

std::string Languages::detectRegion(std::string_view hint, std::string_view body) const
{
    // The first word, without a fence's `{.name}` dressing or a media type's parameters.
    const auto from = hint.find_first_not_of(" \t{.");
    hint = from == View::npos ? View{} : hint.substr(from);
    std::string word(hint.substr(0, hint.find_first_of(" \t,;}")));
    for (char& c : word) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    std::string extension;
    for (const auto& [name, to] : aliases_)
        if (name == word) extension = to;
    if (extension.empty() && builtins_)
        for (const auto& alias : kBuiltinAliases)
            if (alias.hint == word) {
                extension = alias.extension;
                break;
            }
    if (extension.empty() && !word.empty()) {
        if (word.contains('/')) return word.ends_with("+json") ? "json" : word.contains("template") ? "html" : std::string{};
        extension = "." + word;
    }
    std::string language = detect("region" + extension, body);
    // JSON written where script is expected is JSON, when the whole of it reads as JSON: opening like it is not enough.
    const auto first = body.find_first_not_of(" \t\r\n");
    if (language == "javascript" && first != View::npos && (body[first] == '{' || body[first] == '['))
        if (const auto* json = provider("json"); json && !json->outline(body).partial) return "json";
    return language;
}

namespace {

/// From a region's lines (1-based) to the lines of the text that holds it.
void mapLines(OutlineNode& node, const std::vector<int>& lineOf)
{
    const auto map = [&](int& line) {
        if (line > 0) line = lineOf[std::min(static_cast<std::size_t>(line), lineOf.size()) - 1];
    };
    node.wholeLines = false;   // embedded bytes are mapped into host lines, which can also hold host text
    for (int* line : {&node.first, &node.last, &node.nameLine, &node.bodyFrom, &node.bodyTo, &node.closer}) map(*line);
    for (auto& child : node.children) mapLines(child, lineOf);
}

/// Under the deepest node that holds it whole, in line order; a node that would overlap a sibling is left out.
void place(std::vector<OutlineNode>& siblings, OutlineNode node)
{
    const auto at = std::ranges::find_if(siblings, [&](const OutlineNode& s) { return s.last >= node.first; });
    if (at != siblings.end() && at->first <= node.first && at->last >= node.last) return place(at->children, std::move(node));
    if (at != siblings.end() && at->first <= node.last) return;
    siblings.insert(at, std::move(node));
}

constexpr int kEmbeddingDepth = 3;   ///< a page in a fence in a page: further nesting is left as text

/// Keeps the nodes of `kinds` down to `depth` levels; the children of a node that is dropped take its place.
void keepKinds(std::vector<OutlineNode>& nodes, const std::vector<std::string>& kinds, std::uint32_t depth, std::uint32_t level = 1)
{
    std::vector<OutlineNode> kept;
    kept.reserve(nodes.size());
    for (auto& node : nodes) {
        keepKinds(node.children, kinds, depth, level + 1);
        if (level <= depth && std::ranges::binary_search(kinds, node.kind)) kept.push_back(std::move(node));
        else std::ranges::move(node.children, std::back_inserter(kept));
    }
    nodes = std::move(kept);
}

/// Puts a container among identity blocks: under a block that holds more than it, else around the blocks it holds. One that crosses a block is left out.
void adopt(std::vector<OutlineNode>& siblings, OutlineNode node)
{
    auto from = std::ranges::find_if(siblings, [&](const OutlineNode& s) { return s.last >= node.first; });
    if (from != siblings.end() && from->first <= node.first && from->last >= node.last && (from->first < node.first || from->last > node.last))
        return adopt(from->children, std::move(node));
    auto to = from;
    while (to != siblings.end() && to->first <= node.last) {
        if (to->first < node.first || to->last > node.last) return;
        ++to;
    }
    for (auto it = from; it != to; ++it) node.children.push_back(std::move(*it));
    std::ranges::sort(node.children, {}, &OutlineNode::first);
    siblings.insert(siblings.erase(from, to), std::move(node));
}

/// Adds the named nodes of `kinds` among `targets` to `blocks`. A node of data, whose names have no scopes of their own, is named by its path.
void addContainers(std::vector<OutlineNode>& blocks, const std::vector<OutlineNode>& targets, const std::vector<std::string>& kinds, const std::string& path)
{
    for (const auto& target : targets) {
        const bool data = target.separator.empty() && (target.kind == "property" || target.kind == "element");
        const std::string here = !data || path.empty() ? target.name : path + "/" + target.name;
        if (!target.name.empty() && std::ranges::binary_search(kinds, target.kind)) {
            OutlineNode node = target;
            node.children.clear();
            if (data) node.qualifiedName = here;
            adopt(blocks, std::move(node));
        }
        addContainers(blocks, target.children, kinds, data ? here : path);
    }
}

/// One provider's outline of a text: its own, or under a policy that names its language, the blocks of the kinds and depth the policy carries.
Outline outlineByKinds(const OutlineProvider& provider, std::string_view language, std::string_view text, OutlineDetail detail, const IdentityPolicy* policy)
{
    if (!policy) return provider.outline(text, detail);
    const auto named = policy->kinds.find(language);
    const auto limited = policy->depth.find(language);
    if (named == policy->kinds.end() && limited == policy->depth.end()) return provider.outline(text, detail);
    const auto offered = provider.identityKinds();
    std::vector<std::string> kinds;
    if (named != policy->kinds.end()) kinds = named->second;
    else kinds.assign(offered.defaults.begin(), offered.defaults.end());
    std::ranges::sort(kinds);
    constexpr auto unlimited = std::numeric_limits<std::uint32_t>::max();
    const std::uint32_t depth = limited == policy->depth.end() ? unlimited : limited->second;
    Outline out = provider.outline(text, OutlineDetail::blocks);
    // Containers a document may add: those it carries, or under a depth limit all of them, since each is a level whether carried or not.
    std::vector<std::string> added;
    for (const auto kind : offered.optional)
        if (depth != unlimited || std::ranges::binary_search(kinds, kind)) added.emplace_back(kind);
    std::ranges::sort(added);
    if (depth == unlimited) keepKinds(out.nodes, kinds, depth);
    if (!added.empty()) addContainers(out.nodes, provider.outline(text, OutlineDetail::foldTargets).nodes, added, {});
    if (depth != unlimited) keepKinds(out.nodes, kinds, depth);
    return out;
}

/// Moves the first line of each block down past the comments that start their own lines above its signature (the span of a language set to `docComments: outside`).
void leaveDocCommentsOut(std::vector<OutlineNode>& nodes, const std::vector<std::pair<int, int>>& comments)
{
    for (auto& node : nodes) {
        bool moved = true;
        while (moved && node.first < node.nameLine) {
            moved = false;
            for (const auto& [from, to] : comments)
                if (from <= node.first && node.first <= to) { node.first = to + 1; moved = true; break; }
        }
        leaveDocCommentsOut(node.children, comments);
    }
}

/// One provider's outline of a text under the policy: the kinds and depth it carries, and for a language set to `docComments: outside` the spans without their comments.
Outline outlineOf(const OutlineProvider& provider, std::string_view language, std::string_view text, OutlineDetail detail, const IdentityPolicy* policy)
{
    Outline out = outlineByKinds(provider, language, text, detail, policy);
    if (policy && policy->docCommentsOutside.contains(language)) {
        SyntaxNames names;
        if (provider.names(text, {}, names)) leaveDocCommentsOut(out.nodes, names.comments);
    }
    return out;
}

}  // namespace

void Languages::readEmbedded(Outline& outline, std::string_view text, OutlineDetail detail, int depth, const IdentityPolicy* policy) const
{
    if (depth >= kEmbeddingDepth || outline.embedded.empty()) return;
    const auto start = [](const EmbeddedRegion& r) { return r.ranges.empty() ? 0 : r.ranges.front().from; };
    std::ranges::sort(outline.embedded, {}, start);
    std::size_t counted = 0;
    int line = 1;
    std::set<std::string> readers;
    std::string body;
    std::vector<int> lineOf;
    for (auto& region : outline.embedded) {
        // The region's text, and the source line each of its lines starts on. Ranges that are out of order or past the end drop the region.
        body.clear();
        lineOf.clear();
        std::size_t at = counted;
        int atLine = line;
        bool usable = !region.ranges.empty(), opensLine = true;
        for (const auto& range : region.ranges) {
            if (range.from < at || range.to < range.from || range.to > text.size()) {
                usable = false;
                break;
            }
            atLine += static_cast<int>(scan::countNewlines(text.substr(at, range.from - at)));
            for (const char c : text.substr(range.from, range.to - range.from)) {
                if (opensLine) lineOf.push_back(atLine);
                opensLine = c == '\n';
                if (opensLine) ++atLine;
                body += c;
            }
            at = range.to;
        }
        if (!usable || body.empty()) continue;
        counted = at;
        line = atLine;
        region.language = detectRegion(region.hint, body);
        const OutlineProvider* p = provider(region.language);
        if (!p || (!region.identities && detail == OutlineDetail::blocks)) continue;
        Outline inner = outlineOf(*p, region.language, body, detail, region.identities ? policy : nullptr);
        region.provider = inner.provider;
        if (region.identities) readers.insert(inner.provider);
        inner.support = p->legacy() ? OutlineSupport::legacy : OutlineSupport::tree;
        readEmbedded(inner, body, detail, depth + 1, policy);
        outline.partial = outline.partial || inner.partial;
        outline.support = std::max(outline.support, inner.support);
        for (const auto& [from, to] : inner.quoted)
            if (from >= 1 && to >= from && static_cast<std::size_t>(to) <= lineOf.size())
                outline.quoted.emplace_back(lineOf[static_cast<std::size_t>(from - 1)], lineOf[static_cast<std::size_t>(to - 1)]);
        for (auto& node : inner.nodes) {
            mapLines(node, lineOf);
            place(outline.nodes, std::move(node));
        }
    }
    // The readers of the regions that carry identities are part of what produced this outline: a change in one is a change of provider (4.6).
    for (const auto& reader : readers) outline.provider += "+" + reader;
}

const OutlineProvider* Languages::provider(std::string_view language) const
{
    const Entry* best = nullptr;
    for (const auto& e : entries_)
        if (e.language == language && (!best || e.priority > best->priority)) best = &e;
    if (builtins_ && (!best || best->priority <= 0))
        if (const auto* builtin = builtinProvider(language)) return builtin;
    return best ? best->provider.get() : nullptr;
}

Outline Languages::outline(std::string_view path, std::string_view text, OutlineDetail detail) const
{
    return read(path, text, detail, nullptr);
}

Outline Languages::identityOutline(std::string_view path, std::string_view text, const IdentityPolicy& policy) const
{
    return read(path, text, OutlineDetail::blocks, policy.empty() ? nullptr : &policy);
}

std::vector<std::string> Languages::identityKinds(std::string_view language, const IdentityPolicy& policy) const
{
    std::vector<std::string> kinds;
    if (const auto named = policy.kinds.find(language); named != policy.kinds.end()) kinds = named->second;
    else if (const auto* p = provider(language)) {
        for (const auto kind : p->identityKinds().defaults) kinds.emplace_back(kind);
    }
    std::ranges::sort(kinds);
    kinds.erase(std::ranges::unique(kinds).begin(), kinds.end());
    return kinds;
}

std::expected<void, std::string> Languages::validate(const IdentityPolicy& policy) const
{
    for (const auto& [language, kinds] : policy.kinds) {
        const auto* p = provider(language);
        const auto offered = p ? p->identityKinds() : IdentityKinds{};
        if (offered.defaults.empty() && offered.optional.empty()) return std::unexpected("identity." + language + ": no such language to configure");
        for (const auto& kind : kinds) {
            const auto is = [&](std::span<const std::string_view> list) { return std::ranges::find(list, std::string_view(kind)) != list.end(); };
            if (!is(offered.defaults) && !is(offered.optional)) return std::unexpected("identity." + language + ": '" + kind + "' is not a kind it offers");
        }
    }
    for (const auto& language : policy.docCommentsOutside) {
        const auto* p = provider(language);
        const auto offered = p ? p->identityKinds() : IdentityKinds{};
        if (offered.defaults.empty() && offered.optional.empty()) return std::unexpected("identity." + language + ": no such language to configure");
    }
    for (const auto& [language, depth] : policy.depth) {
        const auto* p = provider(language);
        const auto offered = p ? p->identityKinds() : IdentityKinds{};
        if (offered.defaults.empty() && offered.optional.empty()) return std::unexpected("identity." + language + ": no such language to configure");
        if (depth == 0) return std::unexpected("identity." + language + ": depth starts at 1");
    }
    return {};
}

Outline Languages::read(std::string_view path, std::string_view text, OutlineDetail detail, const IdentityPolicy* policy) const
{
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    const std::string language = detect(path, text);
    const OutlineProvider* p = provider(language);
    if (!p) return {language, {}, {}, false, false, OutlineSupport::none, {}};
    Outline o = outlineOf(*p, language, text, detail, policy);
    o.language = language;
    o.support = p->legacy() ? OutlineSupport::legacy : OutlineSupport::tree;
    readEmbedded(o, text, detail, 0, policy);
    return o;
}

std::optional<std::size_t> syntaxErrorCount(std::string_view path, std::string_view text)
{
    const auto* provider = defaultLanguages().provider(defaultLanguages().detect(path, text));
    return provider ? provider->syntaxErrors(text) : std::nullopt;
}

const Languages& defaultLanguages()
{
    static const Languages languages = [] {
        Languages l;
        l.builtins_ = true;
        return l;
    }();
    return languages;
}

}  // namespace sub0canvas
