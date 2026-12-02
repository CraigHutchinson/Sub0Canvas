#include "sub0canvas/outline.hpp"
#include "sub0canvas/markers.hpp"

#include "scan.hpp"

#include <algorithm>
#include <charconv>
#include <iterator>
#include <utility>
#include <set>
#include <cstdlib>
#include <format>
#include <sstream>

namespace sub0canvas {

namespace {

using scan::splitLines;

/// The last component of a qualified name (`Parser::term` -> `term`).
std::string leafName(const std::string& name) { const auto c = name.rfind(':'); return c == std::string::npos ? name : name.substr(c + 1); }

/// Bodies of at most this many lines are never folded.
constexpr int kShowBodyLines = 2;

struct Hidden { int from, to; std::string target, label; };

FoldView viewRows(std::vector<std::string> lines, std::vector<Hidden> hidden, std::string_view path = {}, std::string_view revision = {},
                  bool stripCarriageReturn = false)
{
    FoldView view;
    view.folds.reserve(hidden.size());
    std::size_t next = 0;
    for (int line = 1; line <= static_cast<int>(lines.size()); ++line) {
        if (next < hidden.size() && line == hidden[next].from) {
            auto& h = hidden[next++];
            view.rows.push_back({FoldRowKind::fold, {}, 0, 0, view.folds.size()});
            view.folds.push_back({std::string(path), std::string(revision), std::move(h.target), std::move(h.label), h.from, h.to});
            line = h.to;
            continue;
        }
        auto& text = lines[static_cast<std::size_t>(line - 1)];
        if (stripCarriageReturn)
            while (!text.empty() && text.back() == '\r') text.pop_back();
        view.rows.push_back({FoldRowKind::source, std::move(text), line});
    }
    return view;
}

std::vector<Hidden> closedBodies(const std::vector<FoldRegion>& regions, const std::vector<bool>& open, bool python)
{
    std::vector<Hidden> hidden;
    for (std::size_t i = 0; i < regions.size(); ++i) {
        const auto& region = regions[i];
        const int last = region.bodyTo - (python ? 0 : 1);
        if (!open[i] && last >= region.bodyFrom) hidden.push_back({region.bodyFrom, last, region.name, region.name});
    }
    return hidden;
}

std::size_t sourceRowSize(int number, std::string_view text)
{
    char digits[16];
    const auto width = static_cast<std::size_t>(std::to_chars(digits, digits + sizeof(digits), number).ptr - digits);
    return std::max<std::size_t>(4, width) + 3 + text.size();
}

}  // namespace

std::string renderFoldView(const FoldView& view)
{
    std::string out;
    for (const auto& row : view.rows) {
        switch (row.kind) {
        case FoldRowKind::source:
        case FoldRowKind::changed:
            std::format_to(std::back_inserter(out), "{:4}|{}{}\n", row.number, row.kind == FoldRowKind::changed ? '+' : ' ', row.text);
            break;
        case FoldRowKind::fold: {
            const auto& fold = view.folds.at(row.foldIndex);
            std::format_to(std::back_inserter(out), "      ... ({} lines folded: {}-{}", fold.last - fold.first + 1, fold.first, fold.last);
            if (!fold.label.empty()) out += "; " + fold.label;
            out += ")\n";
            break;
        }
        case FoldRowKind::unchanged:
            std::format_to(std::back_inserter(out), "      ... ({} lines)\n", row.count);
            break;
        case FoldRowKind::removed:
            std::format_to(std::back_inserter(out), "      - ({} removed)\n", row.count);
            break;
        case FoldRowKind::notice:
        case FoldRowKind::request:
            out += row.text + "\n";
            break;
        }
    }
    return out;
}

bool isPythonPath(const std::string& path) { return path.size() > 3 && path.compare(path.size() - 3, 3, ".py") == 0; }

namespace {

template<class OutlineInput>
std::vector<FoldRegion> extractRegions(OutlineInput&& outline, bool all)
{
    std::vector<FoldRegion> out;
    out.reserve(outline.nodes.size());
    for (auto& node : outline.nodes) {
        if (all || node.bodyTo > node.bodyFrom)
            out.push_back({node.nameLine, node.bodyFrom, node.bodyTo, std::forward_like<OutlineInput>(node.qualifiedName), node.first});
    }
    return out;
}

}  // namespace

std::vector<FoldRegion> foldRegionsOf(const Outline& outline, bool all)
{
    return extractRegions(outline, all);
}

std::vector<FoldRegion> foldRegionsFor(const std::string& path, const std::string& text, bool all)
{
    return extractRegions(defaultLanguages().outline(path, text), all);
}

std::vector<FoldRegion> foldRegions(const std::string& text, bool python, bool all)
{
    return extractRegions((python ? indentProvider() : bracesProvider()).outline(text), all);
}

std::string foldedView(const std::string& text, bool python, const std::vector<int>& focus, std::size_t budget)
{
    auto lines = splitLines(text);
    const auto rowSize = [&](std::size_t i) { return sourceRowSize(static_cast<int>(i) + 1, lines[i]); };
    std::size_t fullSize = 0;
    for (std::size_t i = 0; i < lines.size(); ++i) fullSize += rowSize(i);
    if (fullSize <= budget) return renderFoldView(viewRows(std::move(lines), {}));
    auto regions = foldRegions(text, python);
    // Regions holding a focus line stay open (nearest to the failure first) while the budget allows.
    std::vector<bool> open(regions.size(), false);
    std::size_t used = 0;
    {   // the size of the view with everything folded
        std::vector<bool> folded(lines.size(), false);
        for (const auto& r : regions) for (int k = r.bodyFrom; k <= r.bodyTo - (python ? 0 : 1); ++k) folded[static_cast<std::size_t>(k) - 1] = true;
        for (std::size_t i = 0; i < lines.size(); ++i) used += folded[i] ? 0 : rowSize(i);
        used += regions.size() * 60;
    }
    // A body of one or two lines is shown, before any focus: folding it saves at most one line and hides the very line a short test or function is
    // (tier 0 write-tests: a 365-line test file with every one-line TEST body folded, the failing tests unreadable, two empty replies an attempt).
    for (std::size_t r = 0; r < regions.size(); ++r) {
        if (regions[r].bodyTo - regions[r].bodyFrom + (python ? 1 : 0) > kShowBodyLines) continue;
        std::size_t cost = 0;
        for (int k = regions[r].bodyFrom; k <= regions[r].bodyTo - (python ? 0 : 1); ++k) cost += rowSize(static_cast<std::size_t>(k) - 1);
        open[r] = true;
        used += cost;
    }
    for (std::size_t r = 0; r < regions.size(); ++r) {
        if (open[r]) continue;
        bool has = false;
        for (int f : focus) if (f >= regions[r].first && f <= regions[r].bodyTo + 1) has = true;
        if (!has) continue;
        std::size_t cost = 0;
        for (int k = regions[r].bodyFrom; k <= regions[r].bodyTo; ++k) cost += rowSize(static_cast<std::size_t>(k) - 1);
        if (used + cost <= budget) { open[r] = true; used += cost; }
    }
    auto view = viewRows(std::move(lines), closedBodies(regions, open, python));
    view.rows.push_back({FoldRowKind::request,
                         "(folded regions hide their lines: ask for them with  === READ: <path> LINES a-b ===  or  === READ: <path> SYMBOL name ===  )"});
    return renderFoldView(view);
}

namespace {

/// A node a name may open, with the region it stands in.
struct Openable { const OutlineNode* node; std::string within; };

void openables(const std::vector<OutlineNode>& nodes, const std::string& within, std::vector<Openable>& out)
{
    for (const OutlineNode& n : nodes) {
        out.push_back({&n, within});
        openables(n.children, n.kind == "region" ? n.name : within, out);
    }
}

std::string addressOf(const Openable& o) { return o.within.empty() || o.node->kind == "region" ? o.node->qualifiedName : o.within + "/" + o.node->qualifiedName; }

struct NameDiagnostic { std::string text; bool ambiguous; };

/// The nodes `names` open: by region name, function name, qualified name or `region/function`. A name that fits several opens none and is said so.
std::set<const OutlineNode*> resolve(const std::vector<Openable>& all, const std::vector<std::string>& names, std::vector<NameDiagnostic>& notes)
{
    std::set<const OutlineNode*> out;
    for (const std::string& name : names) {
        std::vector<const Openable*> fits;
        for (const Openable& o : all) {
            const OutlineNode& n = *o.node;
            const bool leaf = n.kind != "region" && (n.name == name || leafName(n.qualifiedName) == name);
            if (leaf || n.qualifiedName == name || (!o.within.empty() && n.kind != "region" && (o.within + "/" + n.name == name || o.within + "/" + n.qualifiedName == name)))
                fits.push_back(&o);
        }
        if (fits.size() == 1) {
            out.insert(fits.front()->node);
            continue;
        }
        auto note = "(" + (fits.empty() ? "nothing is named '" + name + "'" : "'" + name + "' names more than one: ");
        for (std::size_t i = 0; i < fits.size(); ++i) note += (i ? ", " : "") + addressOf(*fits[i]);
        notes.push_back({std::move(note) + ")", fits.size() > 1});
    }
    return out;
}

bool holdsOpen(const OutlineNode& n, const std::set<const OutlineNode*>& open)
{
    return std::any_of(n.children.begin(), n.children.end(), [&](const OutlineNode& c) { return open.contains(&c) || holdsOpen(c, open); });
}

/// The nested regions and then the functions a folded region holds.
void heldNames(const OutlineNode& n, std::vector<std::string>& regions, std::vector<std::string>& functions)
{
    for (const OutlineNode& c : n.children) {
        if (c.kind == "region") {
            regions.push_back(c.name);
            heldNames(c, regions, functions);
        } else if (!c.name.empty()) {
            functions.push_back(c.name);
        }
    }
}

std::string regionLabel(const OutlineNode& n)
{
    constexpr std::size_t kNamed = 12;
    std::vector<std::string> names, functions;
    heldNames(n, names, functions);
    names.insert(names.end(), functions.begin(), functions.end());
    std::string label = "region " + n.name;
    for (std::size_t i = 0; i < names.size() && i < kNamed; ++i) label += (i ? ", " : ": ") + names[i];
    if (names.size() > kNamed) label += std::format(", +{} more", names.size() - kNamed);
    return label;
}

void hide(const std::vector<OutlineNode>& nodes, const std::set<const OutlineNode*>& open, const std::string& within, bool python, std::vector<Hidden>& out)
{
    constexpr int kWorthFolding = 3;   // R-VIEW-2: one or two lines show
    const auto fold = [&](int from, int to, std::string target, std::string label) {
        if (to - from + 1 >= kWorthFolding) out.push_back({from, to, std::move(target), std::move(label)});
    };
    for (const OutlineNode& n : nodes) {
        if (open.contains(&n)) continue;
        if (n.kind != "region") {
            if (!within.empty() && n.bodyFrom > 0) fold(n.bodyFrom, python ? n.bodyTo : n.bodyTo - 1, addressOf({&n, within}), n.name);
        } else if (holdsOpen(n, open)) {
            hide(n.children, open, n.name, python, out);
        } else {
            fold(n.first, n.last, n.qualifiedName, regionLabel(n));
        }
    }
}

}  // namespace

std::string sectionView(const std::string& text, bool python, const std::vector<std::string>& openSymbols)
{
    const auto outline = (python ? indentProvider() : bracesProvider()).outline(text);
    const auto regions = foldRegionsOf(outline);
    std::vector<bool> open(regions.size(), false);
    std::vector<NameDiagnostic> notes;
    if (!openSymbols.empty()) {
        std::vector<Openable> all;
        openables(outline.nodes, {}, all);
        const auto selected = resolve(all, openSymbols, notes);
        for (std::size_t i = 0; i < regions.size(); ++i) {
            const auto& region = regions[i];
            open[i] = std::ranges::any_of(selected, [&](const OutlineNode* node) {
                return node->nameLine == region.first && node->qualifiedName == region.name;
            });
        }
    }
    auto view = viewRows(splitLines(text), closedBodies(regions, open, python));
    for (auto& note : notes) view.rows.push_back({FoldRowKind::notice, std::move(note.text)});
    return renderFoldView(view);
}

FoldView regionFoldView(std::string_view path, std::string_view revision, const std::string& text, const std::vector<std::string>& open)
{
    const std::string file(path);
    const Outline outline = nestInMarkerRegions(defaultLanguages().outline(file, text), text, file);
    std::vector<Openable> all;
    openables(outline.nodes, {}, all);
    std::vector<NameDiagnostic> notes;
    std::vector<Hidden> hidden;
    hide(outline.nodes, resolve(all, open, notes), {}, isPythonPath(file), hidden);
    auto view = viewRows(splitLines(text), std::move(hidden), path, revision, true);
    for (auto& note : notes) view.rows.push_back({FoldRowKind::notice, std::move(note.text)});
    if (outline.partial)
        view.rows.push_back({FoldRowKind::notice, "(the region markers are unbalanced, repeated or out of place: some regions may be missing)"});
    if (!view.folds.empty())
        view.rows.push_back({FoldRowKind::request, "(to open a fold:  === READ: " + file + " SYMBOL <name> ===  )"});
    return view;
}

std::string regionView(const std::string& path, const std::string& text, const std::vector<std::string>& open)
{
    return renderFoldView(regionFoldView(path, {}, text, open));
}

std::vector<ReadRequest> parseReadRequests(const std::string& reply)
{
    std::vector<ReadRequest> out;
    std::size_t pos = 0;
    while ((pos = reply.find("=== READ:", pos)) != std::string::npos) {
        const auto eol = reply.find('\n', pos);
        const std::string head = reply.substr(pos + 9, (eol == std::string::npos ? reply.size() : eol) - pos - 9);
        pos += 9;
        std::string h = head;
        const auto close = h.rfind("===");
        if (close != std::string::npos) h.erase(close);
        std::istringstream in(h);
        ReadRequest r;
        std::string kind;
        in >> r.path >> kind;
        if (r.path.empty()) continue;
        if (kind == "LINES" || kind == "LINE") {
            std::string spec;
            in >> spec;
            r.from = std::atoi(spec.c_str());
            const auto dash = spec.find('-');
            r.to = dash == std::string::npos ? r.from : std::atoi(spec.c_str() + dash + 1);
        } else if (kind == "SYMBOL") in >> r.symbol;
        else if (!kind.empty()) continue;
        out.push_back(r);   // a path alone (no LINES, no SYMBOL) asks for the outline, never the whole file (catalogue row 36)
    }
    return out;
}

std::string answerRead(const ReadRequest& r, const std::string& text, bool python, int maxLines)
{
    const auto lines = splitLines(text);
    int from = r.from, to = r.to;
    if (r.symbol.empty() && from == 0 && to == 0)
        return "=== " + r.path + " outline (" + std::to_string(lines.size()) + " lines; bodies are folded: name LINES a-b or SYMBOL name to read one) ===\n" + sectionView(text, python, {});
    if (!r.symbol.empty()) {
        const auto outline = nestInMarkerRegions((python ? indentProvider() : bracesProvider()).outline(text), text, r.path);
        std::vector<Openable> all;
        openables(outline.nodes, {}, all);
        std::vector<NameDiagnostic> notes;
        const auto selected = resolve(all, {r.symbol}, notes);
        if (selected.empty()) {
            if (notes.empty() || !notes.front().ambiguous)
                return "=== " + r.path + ": no function named '" + r.symbol + "' (use LINES a-b) ===\n";
            return renderFoldView({{{FoldRowKind::notice, std::move(notes.front().text)}}, {}});
        }
        const OutlineNode& node = **selected.begin();
        from = node.kind == "region" ? node.first : node.nameLine;
        to = node.kind == "region" ? node.last : node.bodyTo + (python ? 0 : 1);
    }
    if (from < 1 || to < from || from > static_cast<int>(lines.size())) return "=== " + r.path + ": lines " + std::to_string(r.from) + "-" + std::to_string(r.to) + " do not exist (the file has " + std::to_string(lines.size()) + " lines) ===\n";
    to = std::min({to, static_cast<int>(lines.size()), from + maxLines - 1});
    FoldView view;
    view.rows.push_back({FoldRowKind::notice, "=== " + r.path + " lines " + std::to_string(from) + "-" + std::to_string(to) + " ==="});
    for (int k = from; k <= to; ++k)
        view.rows.push_back({FoldRowKind::source, lines[static_cast<std::size_t>(k) - 1], k});
    return renderFoldView(view);
}

}  // namespace sub0canvas
