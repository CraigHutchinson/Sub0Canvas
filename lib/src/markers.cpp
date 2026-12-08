#include "sub0canvas/markers.hpp"

#include "outline_targets.hpp"
#include "region_markers.hpp"
#include "scan.hpp"

#include <algorithm>
#include <initializer_list>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace sub0canvas {

namespace {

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

}  // namespace

bool detail::writesRegionMarker(std::string_view text)
{
    for (std::size_t at = text.find("region"); at != text.npos;) {
        const std::size_t before = text.rfind('\n', at);
        const std::size_t end = std::min(text.find('\n', at), text.size());
        std::string_view line = text.substr(before == text.npos ? 0 : before + 1, end - (before == text.npos ? 0 : before + 1));
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.remove_suffix(1);
        if (markerOf(line, false) || markerOf(line, true)) return true;
        at = text.find("region", end);
    }
    return false;
}

Outline nestInMarkerRegions(Outline outline, std::string_view text, std::string_view path)
{
    const auto insideBlock = [](auto&& self, const std::vector<OutlineNode>& nodes, int line) -> bool {
        for (const auto& node : nodes) {
            if (node.first >= line) break;
            if (line <= node.last && (node.bodyFrom > 0 || self(self, node.children, line))) return true;
        }
        return false;
    };
    const bool python = outline.language == "python" || path.ends_with(".py");
    const bool script = outline.language == "javascript" || outline.language == "typescript" || outline.language == "tsx";
    // In these a `/*` is a path or a pattern, not the start of a comment.
    const bool scanned = std::ranges::none_of(std::initializer_list<std::string_view>{"markdown", "bash", "powershell", "cmake", "yaml", "toml", "xml", "json"},
                                              [&](std::string_view language) { return outline.language == language; });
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
        // The tree says what is a string or comment. It has no node for one that is never closed, so the languages that write them as C or Python do are
        // scanned as well, and a file no grammar reads is only scanned.
        bool code = inside.empty();
        if (scanned) scan::trackMultiline(s, script, python, inside);
        if (std::ranges::any_of(outline.quoted, [line](const auto& range) { return line >= range.first && line <= range.second; })) code = false;
        if (!code) continue;
        const auto marker = markerOf(s, python);
        if (!marker || insideBlock(insideBlock, outline.nodes, line)) continue;
        if (marker->begins) {
            OutlineNode r;
            r.kind = "region";
            r.name = marker->name;
            r.qualifiedName = r.name;
            r.signature = std::string{s};
            r.first = r.nameLine = line;
            if (r.name.empty() || !names.insert(r.name).second) outline.markerPartial = true;
            open.push_back(std::move(r));
        } else if (open.empty()) {
            outline.markerPartial = true;
        } else {
            OutlineNode r = std::move(open.back());
            open.pop_back();
            r.last = r.bodyTo = r.closer = line;
            r.bodyFrom = r.first + 1;
            if (!marker->name.empty() && marker->name != r.name) outline.markerPartial = true;
            if (!r.name.empty()) closed.push_back(std::move(r));
        }
    }
    if (!open.empty()) outline.markerPartial = true;
    // A dotted name says where a region belongs: one written outside the region its name puts it in is reported.
    for (const OutlineNode& outer : closed)
        for (const OutlineNode& r : closed)
            if (r.name.starts_with(outer.name + ".") && (r.first < outer.first || r.last > outer.last)) outline.markerPartial = true;
    // Outermost first, so each region and block finds its parent already placed.
    std::ranges::sort(closed, {}, &OutlineNode::first);
    if (detail::mergeOutlineTargets(outline, std::move(closed))) outline.markerPartial = true;
    return outline;
}

Outline markerOutline(std::string_view path, std::string_view text)
{
    return nestInMarkerRegions(defaultLanguages().outline(path, text), text, path);
}

}  // namespace sub0canvas
