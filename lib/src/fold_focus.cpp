#include "fold_focus.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <set>

namespace sub0canvas::detail {
namespace {

std::string_view folderOf(std::string_view path)
{
    const auto slash = path.rfind('/');
    return slash == std::string_view::npos ? std::string_view{} : path.substr(0, slash);
}

std::vector<std::string_view> segments(std::string_view folder)
{
    std::vector<std::string_view> out;
    while (!folder.empty()) {
        const auto slash = folder.find('/');
        out.push_back(folder.substr(0, slash));
        folder = slash == std::string_view::npos ? std::string_view{} : folder.substr(slash + 1);
    }
    return out;
}

std::size_t steps(std::string_view from, std::string_view to)
{
    const auto a = segments(from), b = segments(to);
    const auto shared = static_cast<std::size_t>(std::ranges::mismatch(a, b).in1 - a.begin());
    return a.size() + b.size() - 2 * shared;
}

/// `folder/name` with `.` and `..` settled; empty when it leaves the root.
std::string joinedPath(std::string_view folder, std::string_view name)
{
    auto parts = segments(folder);
    for (const auto part : segments(name)) {
        if (part.empty() || part == ".") continue;
        if (part == "..") {
            if (parts.empty()) return {};
            parts.pop_back();
        } else parts.push_back(part);
    }
    std::string out;
    for (const auto part : parts) out += (out.empty() ? "" : "/") + std::string(part);
    return out;
}

/// A module or header as a line names it. `relative` names are settled from the file's folder only.
struct Reference { std::string name; bool relative = false; };

std::string_view stripped(std::string_view line)
{
    const auto from = line.find_first_not_of(" \t");
    if (from == std::string_view::npos) return {};
    line.remove_prefix(from);
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t' || line.back() == ';')) line.remove_suffix(1);
    return line;
}

/// The text between the first quote at or after `from` and its match.
std::optional<std::string_view> quoted(std::string_view line, std::size_t from)
{
    const auto open = line.find_first_of("\"'", from);
    if (open == std::string_view::npos) return std::nullopt;
    const auto close = line.find(line[open], open + 1);
    if (close == std::string_view::npos) return std::nullopt;
    return line.substr(open + 1, close - open - 1);
}

void includeOf(std::string_view line, std::vector<Reference>& out)
{
    if (!line.starts_with('#')) return;
    line = stripped(line.substr(1));
    if (!line.starts_with("include")) return;
    line = stripped(line.substr(7));
    if (line.size() < 2 || (line.front() != '"' && line.front() != '<')) return;
    const auto close = line.find(line.front() == '"' ? '"' : '>', 1);
    if (close != std::string_view::npos) out.push_back({std::string(line.substr(1, close - 1))});
}

/// `a.b` as a path; leading dots climb from the file's folder.
Reference pythonModule(std::string_view module)
{
    std::size_t dots = 0;
    while (dots < module.size() && module[dots] == '.') ++dots;
    Reference out{{}, dots > 0};
    for (std::size_t i = 1; i < dots; ++i) out.name += "../";
    for (const char c : module.substr(dots)) out.name += c == '.' ? '/' : c;
    return out;
}

void pythonImportOf(std::string_view line, std::vector<Reference>& out)
{
    const auto word = [](std::string_view text) { return text.substr(0, text.find_first_of(" \t,()#")); };
    if (line.starts_with("from ")) {
        line = stripped(line.substr(5));
        const auto module = word(line);
        const auto at = line.find(" import ");
        if (module.empty() || at == std::string_view::npos) return;
        const auto base = pythonModule(module);
        out.push_back(base);
        // `from package import module`: each name may be a file of its own.
        for (auto names = line.substr(at + 8); !(names = stripped(names)).empty();) {
            const auto comma = names.find(',');
            const auto name = word(stripped(names.substr(0, comma)).substr(names.starts_with('(') ? 1 : 0));
            if (!name.empty() && name != "*") out.push_back({base.name.empty() || base.name.ends_with('/') ? base.name + std::string(name) : base.name + "/" + std::string(name), base.relative});
            names = comma == std::string_view::npos ? std::string_view{} : names.substr(comma + 1);
        }
    } else if (line.starts_with("import ")) {
        for (auto names = line.substr(7); !(names = stripped(names)).empty();) {
            const auto comma = names.find(',');
            if (const auto name = word(names.substr(0, comma)); !name.empty()) out.push_back(pythonModule(name));
            names = comma == std::string_view::npos ? std::string_view{} : names.substr(comma + 1);
        }
    }
}

void scriptImportOf(std::string_view line, std::vector<Reference>& out)
{
    std::optional<std::string_view> name;
    if (const auto at = line.find("require("); at != std::string_view::npos) name = quoted(line, at);
    else if (const auto from = line.find(" from "); from != std::string_view::npos) name = quoted(line, from);
    else if (line.starts_with("import ") || line.starts_with("import(")) name = quoted(line, 6);
    if (name && !name->empty()) out.push_back({std::string(*name), name->starts_with('.')});
}

bool endsIn(std::string_view path, std::initializer_list<std::string_view> endings)
{
    return std::ranges::any_of(endings, [&](std::string_view ending) { return path.ends_with(ending); });
}

}  // namespace

std::vector<std::string> referencedFiles(std::string_view path, std::string_view text, const std::vector<std::string>& listing)
{
    const bool python = endsIn(path, {".py", ".pyi"});
    const bool script = endsIn(path, {".js", ".mjs", ".cjs", ".jsx", ".ts", ".tsx"});
    std::vector<Reference> references;
    for (auto rest = text; !rest.empty();) {
        const auto newline = rest.find('\n');
        const auto line = stripped(rest.substr(0, newline));
        rest = newline == std::string_view::npos ? std::string_view{} : rest.substr(newline + 1);
        if (python) pythonImportOf(line, references);
        else if (script) scriptImportOf(line, references);
        else includeOf(line, references);
    }
    const std::vector<std::string_view> endings = python ? std::vector<std::string_view>{".py", ".pyi", "/__init__.py"}
        : script ? std::vector<std::string_view>{"", ".js", ".mjs", ".cjs", ".ts", ".tsx", "/index.js", "/index.ts"}
                 : std::vector<std::string_view>{""};
    const std::set<std::string_view> listed(listing.begin(), listing.end());
    const auto folder = folderOf(path);
    std::set<std::string> found;
    for (const auto& reference : references) {
        if (reference.name.empty()) continue;
        std::optional<std::string> match;
        for (const auto ending : endings) {
            const auto beside = joinedPath(folder, reference.name + std::string(ending));
            if (listed.contains(beside)) { match = beside; break; }
        }
        if (!match && !reference.relative) {
            std::size_t nearest = std::numeric_limits<std::size_t>::max();
            for (const auto ending : endings) {
                const auto tail = reference.name + std::string(ending);
                for (const auto& candidate : listing) {
                    if (candidate != tail && !candidate.ends_with("/" + tail)) continue;
                    if (const auto distance = steps(folder, folderOf(candidate)); distance < nearest) nearest = distance, match = candidate;
                }
                if (match) break;
            }
        }
        if (match && *match != path) found.insert(std::move(*match));
    }
    return {found.begin(), found.end()};
}

namespace {
/// The paths the requests name: a file, or a folder ending in `/` (the project is `./`, which focuses nothing).
std::vector<std::string_view> focused(const FoldSpec& spec)
{
    std::vector<std::string_view> out;
    for (const auto& request : spec.requests) {
        const std::string_view path = request.path;
        if (!path.empty() && path != "." && path != "./") out.push_back(path);
    }
    return out;
}

std::string_view focusFolder(std::string_view path) { return path.ends_with('/') ? path.substr(0, path.size() - 1) : folderOf(path); }
}  // namespace

std::size_t folderDistance(const FoldSpec& spec, std::string_view folder)
{
    std::size_t best = std::numeric_limits<std::size_t>::max();
    for (const auto path : focused(spec)) best = std::min(best, steps(focusFolder(path), folder));
    for (const auto& path : spec.nearest) best = std::min(best, steps(focusFolder(path), folder));
    return best == std::numeric_limits<std::size_t>::max() ? 0 : best;
}

std::vector<FileRef> byFocus(const FoldSpec& spec, std::vector<FileRef> files, const DocumentSource& source)
{
    const auto focus = focused(spec);
    const auto isFocus = [&](std::string_view path) {
        return std::ranges::any_of(focus, [&](std::string_view named) { return named.ends_with('/') ? path.starts_with(named) : path == named; });
    };
    std::vector<std::string> listing;
    std::vector<FileRef> asked;
    for (const auto& file : files) {
        listing.push_back(file.path);
        if (isFocus(file.path)) asked.push_back(file);
    }
    std::set<std::string> referenced;
    const auto texts = asked.empty() ? std::vector<FileText>{} : source.read(asked);
    for (std::size_t i = 0; i < asked.size() && i < texts.size(); ++i)
        if (texts[i].presence == Presence::present)
            for (auto& found : referencedFiles(asked[i].path, texts[i].text, listing)) referenced.insert(std::move(found));

    std::map<std::string_view, std::size_t> named;
    for (std::size_t i = 0; i < spec.nearest.size(); ++i) named.try_emplace(spec.nearest[i], i);
    // (class, order within the class): the focus, the caller's ranking, what the focus refers to, then the steps from its folders (0: beside it).
    const auto rank = [&](const FileRef& file) -> std::pair<int, std::size_t> {
        if (isFocus(file.path)) return {0, 0};
        if (const auto at = named.find(file.path); at != named.end()) return {1, at->second};
        if (referenced.contains(file.path)) return {2, 0};
        return {3, folderDistance(spec, folderOf(file.path))};
    };
    std::vector<std::pair<std::pair<int, std::size_t>, FileRef>> ranked;
    ranked.reserve(files.size());
    for (auto& file : files) {
        const auto at = rank(file);
        ranked.emplace_back(at, std::move(file));
    }
    std::ranges::stable_sort(ranked, {}, [](const auto& entry) { return entry.first; });
    std::vector<FileRef> out;
    out.reserve(ranked.size());
    for (auto& entry : ranked) out.push_back(std::move(entry.second));
    return out;
}

}  // namespace sub0canvas::detail
