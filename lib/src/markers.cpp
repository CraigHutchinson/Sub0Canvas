#include "sub0canvas/markers.hpp"

#include <algorithm>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace sub0canvas {

namespace {

/// Puts `node` into the innermost of `into` that holds it whole; false when a region boundary cuts it.
bool placeInRegion(std::vector<OutlineNode>& into, OutlineNode&& node)
{
    for (OutlineNode& r : into) {
        if (r.kind != "region" || node.last < r.first || node.first > r.last) continue;
        if (node.first > r.first && node.last < r.last) return placeInRegion(r.children, std::move(node));
        return false;
    }
    const auto at = std::find_if(into.begin(), into.end(), [&](const OutlineNode& n) { return n.first > node.first; });
    into.insert(at, std::move(node));
    return true;
}

struct Marker { bool begins; std::string name; };

/// The marker a line (trimmed) writes, in any of the editors' comment forms; `# region` with a space only in Python, where it cannot be a heading.
std::optional<Marker> markerOf(std::string_view s, bool python)
{
    bool closed = false;
    const auto strip = [&](std::string_view open, std::string_view close) {
        if (!s.starts_with(open)) return false;
        s.remove_prefix(open.size());
        if (!close.empty() && s.ends_with(close)) s.remove_suffix(close.size());
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
        closed = true;
        return true;
    };
    if (strip("//", "") || strip("/*", "*/") || strip("<!--", "-->")) {
        if (!strip("#", "")) return std::nullopt;
    } else if (!strip("#pragma ", "")) {
        if (python) {
            if (!strip("#", "")) return std::nullopt;
        } else if (s.starts_with("#region") || s.starts_with("#endregion")) {
            s.remove_prefix(1);
        } else {
            return std::nullopt;
        }
    }
    const auto word = [&](std::string_view w) { return s.starts_with(w) && (s.size() == w.size() || s[w.size()] == ' ' || s[w.size()] == '\t'); };
    const bool begins = word("region");
    if (!begins && !word("endregion")) return std::nullopt;
    s.remove_prefix(begins ? 6 : 9);
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    return Marker{begins, std::string{s.substr(0, s.find_first_of(" \t"))}};
}

/// Follows block comments, and the multi-line strings of script and Python, over one line. Quotes end with their line, so an apostrophe in prose hides nothing.
void scanLine(std::string_view line, bool script, bool python, std::string& inside)
{
    for (std::size_t i = 0; i < line.size(); ++i) {
        const std::string_view rest = line.substr(i);
        if (!inside.empty()) {
            if (rest.starts_with(inside)) {
                i += inside.size() - 1;
                inside.clear();
            } else if (line[i] == '\\') {
                ++i;
            }
        } else if (python) {
            if (rest.starts_with(std::string(3, '"')) || rest.starts_with(std::string(3, static_cast<char>(39)))) {
                inside = std::string{rest.substr(0, 3)};
                i += 2;
            } else if (line[i] == '#') {
                return;
            }
        } else if (rest.starts_with("//")) {
            return;
        } else if (rest.starts_with("/*")) {
            inside = "*/";
            ++i;
        } else if (script && line[i] == '`') {
            inside = "`";
        } else if (line[i] == '"' || line[i] == '\'') {
            std::size_t j = i + 1;
            while (j < line.size() && line[j] != line[i]) j += line[j] == '\\' ? 2 : 1;
            if (j < line.size()) i = j;
        }
    }
}

}  // namespace

Outline nestInMarkerRegions(Outline outline, std::string_view text, std::string_view path)
{
    const auto insideBlock = [&](int line) {
        return std::any_of(outline.nodes.begin(), outline.nodes.end(), [&](const OutlineNode& n) { return line > n.first && line <= n.last; });
    };
    const bool python = path.ends_with(".py");
    const bool script = path.ends_with(".js") || path.ends_with(".mjs") || path.ends_with(".cjs") || path.ends_with(".ts") || path.ends_with(".jsx") || path.ends_with(".tsx");
    std::vector<OutlineNode> open, closed;   // closed regions arrive innermost first
    std::set<std::string> names;
    std::string inside;
    int line = 0;
    for (std::size_t start = 0; start < text.size();) {
        const std::size_t end = std::min(text.find('\n', start), text.size());
        std::string_view s = text.substr(start, end - start);
        start = end + 1;
        ++line;
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
        while (!s.empty() && (s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
        const bool code = inside.empty();
        scanLine(s, script, python, inside);
        if (!code) continue;
        const auto marker = markerOf(s, python);
        if (!marker || insideBlock(line)) continue;
        if (marker->begins) {
            OutlineNode r;
            r.kind = "region";
            r.name = marker->name;
            r.qualifiedName = r.name;
            r.signature = std::string{s};
            r.first = r.nameLine = line;
            if (r.name.empty() || !names.insert(r.name).second) outline.partial = true;
            open.push_back(std::move(r));
        } else if (open.empty()) {
            outline.partial = true;
        } else {
            OutlineNode r = std::move(open.back());
            open.pop_back();
            r.last = r.bodyTo = line;
            r.bodyFrom = r.first + 1;
            if (!marker->name.empty() && marker->name != r.name) outline.partial = true;
            if (!r.name.empty()) closed.push_back(std::move(r));
        }
    }
    if (!open.empty()) outline.partial = true;
    // A dotted name says where a region belongs: one written outside the region its name puts it in is reported.
    for (const OutlineNode& outer : closed)
        for (const OutlineNode& r : closed)
            if (r.name.starts_with(outer.name + ".") && (r.first < outer.first || r.last > outer.last)) outline.partial = true;
    // Outermost first, so each region and block finds its parent already placed.
    std::sort(closed.begin(), closed.end(), [](const OutlineNode& a, const OutlineNode& b) { return a.first < b.first; });
    std::vector<OutlineNode> nodes;
    for (OutlineNode& r : closed)
        if (!placeInRegion(nodes, std::move(r))) outline.partial = true;
    for (OutlineNode& n : outline.nodes)
        if (!placeInRegion(nodes, std::move(n))) outline.partial = true;
    outline.nodes = std::move(nodes);
    return outline;
}

}  // namespace sub0canvas
