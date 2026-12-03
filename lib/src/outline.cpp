#include "sub0canvas/outline.hpp"
#include "sub0canvas/markers.hpp"

#include "fold_overlays.hpp"
#include "reply_framing.hpp"
#include "scan.hpp"

#include <algorithm>
#include <charconv>
#include <iterator>
#include <map>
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

struct Hidden { int from, to; std::string target, label; FoldLevel level = FoldLevel::names; };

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
            view.folds.push_back({std::string(path), std::string(revision), std::move(h.target), std::move(h.label), h.from, h.to, h.level});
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

template<class Write>
void writeFoldRow(const FoldView& view, const FoldRow& row, Write write)
{
    switch (row.kind) {
    case FoldRowKind::source:
    case FoldRowKind::changed:
        write("{:4}|{}{}\n", row.number, row.kind == FoldRowKind::changed ? '+' : ' ', row.text);
        break;
    case FoldRowKind::fold: {
        const auto& fold = view.folds.at(row.foldIndex);
        write("      ... ({} lines folded: {}-{}", fold.last - fold.first + 1, fold.first, fold.last);
        if (!fold.label.empty()) write("; {}", fold.label);
        for (const auto& count : fold.overlayCounts) {
            write("; {}:", count.layer);
            for (const auto& address : count.addresses) write(" {}", address);
            if (count.total > count.addresses.size()) write(" +{}", count.total - count.addresses.size());
        }
        write(")\n");
        break;
    }
    case FoldRowKind::unchanged:
        write("      ... ({} lines)\n", row.count);
        break;
    case FoldRowKind::removed:
        write("      - ({} removed)\n", row.count);
        break;
    case FoldRowKind::notice:
    case FoldRowKind::request:
    case FoldRowKind::overlay:
    case FoldRowKind::overlayFooter:
        write("{}\n", row.text);
        break;
    }
}

template<class Write>
void writeFoldRows(const FoldView& view, Write write)
{
    for (const auto& row : view.rows) writeFoldRow(view, row, write);
}

}  // namespace

std::string renderFoldView(const FoldView& view)
{
    std::string out;
    writeFoldRows(view, [&]<class... Args>(std::format_string<Args...> format, Args&&... args) {
        std::format_to(std::back_inserter(out), format, std::forward<Args>(args)...);
    });
    return out;
}

void collectFoldEchoes(const FoldView& view, FoldEchoes& echoes)
{
    for (const auto& row : view.rows) {
        if (row.kind == FoldRowKind::source || row.kind == FoldRowKind::changed) continue;
        std::string rendered;
        writeFoldRow(view, row, [&]<class... Args>(std::format_string<Args...> format, Args&&... args) {
            std::format_to(std::back_inserter(rendered), format, std::forward<Args>(args)...);
        });
        if (rendered.ends_with('\n')) rendered.pop_back();
        if (!rendered.empty()) echoes.insert(std::move(rendered));
    }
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

std::vector<FoldRegion> foldRegionsFor(std::string_view path, const std::string& text, bool all)
{
    return extractRegions(defaultLanguages().outline(path, text), all);
}

std::vector<FoldRegion> foldRegions(const std::string& text, bool python, bool all)
{
    return foldRegionsFor(python ? "_.py" : "_.cpp", text, all);
}

std::vector<const FoldRegion*> matchingFoldRegions(std::span<const FoldRegion> regions, std::string_view symbol)
{
    if (symbol.empty()) return {};
    std::vector<const FoldRegion*> exact, suffix;
    for (const auto& region : regions) {
        const std::string_view name(region.name);
        if (name == symbol) exact.push_back(&region);
        else if (name.size() > symbol.size() && name.ends_with(symbol)) {
            const auto qualifier = name.substr(0, name.size() - symbol.size());
            if (qualifier.ends_with("::") || qualifier.ends_with('.')) suffix.push_back(&region);
        }
    }
    return exact.empty() ? std::move(suffix) : std::move(exact);
}

std::string foldedView(const std::string& text, bool python, const std::vector<int>& focus, std::size_t budget)
{
    return foldedViewFor(python ? "_.py" : "_.cpp", text, focus, budget);
}

std::string foldedViewFor(std::string_view path, const std::string& text, const std::vector<int>& focus, std::size_t budget)
{
    auto lines = splitLines(text);
    const auto rowSize = [&](std::size_t i) { return sourceRowSize(static_cast<int>(i) + 1, lines[i]); };
    std::size_t fullSize = 0;
    for (std::size_t i = 0; i < lines.size(); ++i) fullSize += rowSize(i);
    if (fullSize <= budget) return renderFoldView(viewRows(std::move(lines), {}));
    const auto outline = defaultLanguages().outline(path, text);
    const bool python = outline.language == "python";
    auto regions = foldRegionsOf(outline);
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

/// The nodes `names` open: by region name, function name, qualified name or `region/function`. A name that fits several opens none and is said so,
/// unless `everyMatch` asks for all of them.
std::set<const OutlineNode*> resolve(const std::vector<Openable>& all, const std::vector<std::string>& names, std::vector<NameDiagnostic>& notes, bool everyMatch = false)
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
        if (fits.size() == 1 || (everyMatch && !fits.empty())) {
            for (const Openable* fit : fits) out.insert(fit->node);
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
    return sectionViewFor(python ? "_.py" : "_.cpp", text, openSymbols);
}

std::string sectionViewFor(std::string_view path, const std::string& text, const std::vector<std::string>& openSymbols)
{
    const auto outline = defaultLanguages().outline(path, text);
    const bool python = outline.language == "python";
    const auto regions = foldRegionsOf(outline);
    std::vector<bool> open(regions.size(), false);
    std::vector<NameDiagnostic> notes;
    if (!openSymbols.empty()) {
        std::vector<Openable> all;
        openables(outline.nodes, {}, all);
        const auto selected = resolve(all, openSymbols, notes, true);   // an owner opens its function by name, which another class or overload may share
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
    if (outline.markerPartial)
        view.rows.push_back({FoldRowKind::notice, "(the region markers are unbalanced, repeated or out of place: some regions may be missing)"});
    if (!view.folds.empty())
        view.rows.push_back({FoldRowKind::request, "(to open a fold:  === READ: " + file + " SYMBOL <name> ===  )"});
    return view;
}

std::string regionView(const std::string& path, const std::string& text, const std::vector<std::string>& open)
{
    return renderFoldView(regionFoldView(path, {}, text, open));
}

namespace {

using Levels = std::map<const OutlineNode*, FoldLevel>;
using Ancestors = std::set<const OutlineNode*>;

FoldLevel more(FoldLevel level)
{
    if (level == FoldLevel::full) return level;
    return static_cast<FoldLevel>(static_cast<int>(level) + 1);
}

bool markAncestors(const OutlineNode& node, const Levels& selected, Ancestors& ancestors)
{
    bool descendant = false;
    for (const auto& child : node.children) {
        if (markAncestors(child, selected, ancestors)) descendant = true;
    }
    if (descendant) ancestors.insert(&node);
    return descendant || selected.contains(&node);
}

std::optional<std::pair<int, int>> sourceRange(std::string_view address)
{
    const auto dash = address.find('-');
    if (dash == address.npos) return std::nullopt;
    int first = 0, last = 0;
    const auto begin = address.data(), end = begin + address.size(), separator = begin + dash;
    const auto [a, ea] = std::from_chars(begin, separator, first);
    const auto [b, eb] = std::from_chars(separator + 1, end, last);
    if (ea != std::errc{} || eb != std::errc{} || a != separator || b != end) return std::nullopt;
    return std::pair(first, last);
}

std::string foldLabel(const OutlineNode& node, FoldLevel level)
{
    if (node.kind == "function" || node.kind == "method" || node.kind == "declaration") return node.name;
    std::string label = node.kind + " " + node.name;
    if (level == FoldLevel::line || node.children.empty()) return label;
    constexpr std::size_t kMaxNames = 12;
    std::size_t names = 0;
    for (const auto& child : node.children) {
        if (child.name.empty()) continue;
        if (names < kMaxNames) label += (names == 0 ? ": " : ", ") + child.name;
        ++names;
    }
    if (names > kMaxNames) label += std::format(", +{} more", names - kMaxNames);
    return label;
}

class FoldPlan
{
public:
    FoldPlan(bool python, const Levels& levels, const Ancestors& ancestors)
        : python_(python), levels_(levels), ancestors_(ancestors)
    {
    }

    void plan(const OutlineNode& node, FoldLevel parentLevel, std::string_view within = {})
    {
        const std::string_view childRegion = node.kind == "region" ? node.name : within;
        auto level = parentLevel;
        if (const auto selected = levels_.find(&node); selected != levels_.end()) level = std::max(level, selected->second);
        if (ancestors_.contains(&node)) level = std::max(level, FoldLevel::signatures);
        if (level == FoldLevel::full) return;
        if (level == FoldLevel::line) {
            hide(node, node.first, node.last, level, within);
            return;
        }

        if (node.kind == "function" || node.kind == "method") {
            const int last = python_ ? node.bodyTo : node.bodyTo - 1;
            int cursor = node.bodyFrom;
            for (const auto& child : node.children) {
                if (child.first < cursor || child.last > last) continue;
                if (level < FoldLevel::declarations && !ancestors_.contains(&child) && !levels_.contains(&child)) continue;
                hide(node, cursor, child.first - 1, level, within);
                plan(child, FoldLevel::names, childRegion);
                cursor = child.last + 1;
            }
            hide(node, cursor, last, level, within);
            return;
        }
        if (level == FoldLevel::names) {
            hide(node, node.first, node.last, level, within);
            return;
        }
        if (level == FoldLevel::declarations) {
            for (const auto& child : node.children) plan(child, level, childRegion);
            return;
        }

        int cursor = node.first + 1;   // a container retains its first and last lines at signature detail
        for (const auto& child : node.children) {
            hide(node, cursor, child.first - 1, level, within);
            plan(child, FoldLevel::names, childRegion);
            cursor = child.last + 1;
        }
        hide(node, cursor, node.last - 1, level, within);
    }

    std::vector<Hidden> ranges;

private:
    void hide(const OutlineNode& node, int first, int last, FoldLevel level, std::string_view within)
    {
        if (first > 0 && last - first >= 2) ranges.push_back({first, last, addressOf({&node, std::string(within)}), foldLabel(node, level), level});
    }

    bool python_;
    const Levels& levels_;
    const Ancestors& ancestors_;
};

/// Explicit READ ranges punch holes in the planned folds. They may cut through a structural target.
std::vector<Hidden> openSourceRanges(std::vector<Hidden> hidden, std::vector<std::pair<int, int>>& open)
{
    if (open.empty()) return hidden;
    std::ranges::sort(open);
    std::size_t distinct = 1;
    for (std::size_t i = 1; i < open.size(); ++i) {
        auto& previous = open[distinct - 1];
        if (open[i].first - 1 <= previous.second)
            previous.second = std::max(previous.second, open[i].second);
        else
            open[distinct++] = open[i];
    }
    open.resize(distinct);

    std::vector<Hidden> out;
    std::size_t next = 0;
    for (auto& fold : hidden) {
        while (next < open.size() && open[next].second < fold.from) ++next;
        int cursor = fold.from;
        for (std::size_t i = next; i < open.size() && open[i].first <= fold.to; ++i) {
            if (open[i].first - cursor >= 3)
                out.push_back({cursor, open[i].first - 1, fold.target, fold.label, fold.level});
            if (open[i].second >= fold.to) {
                cursor = fold.to;
                break;
            }
            cursor = std::max(cursor, open[i].second + 1);
        }
        if (fold.to - cursor >= 2) {
            fold.from = cursor;
            out.push_back(std::move(fold));
        }
    }
    return out;
}

FoldView planFile(const FileRef& file, const std::string& text, const FoldSpec& spec)
{
    auto lines = splitLines(text);
    if (lines.empty()) return {};
    auto outline = nestInMarkerRegions(defaultLanguages().outline(file.path, text, OutlineDetail::foldTargets), text, file.path);
    const int last = static_cast<int>(lines.size());
    OutlineNode root{"file", file.path, file.path, 1, last, 1, 0, 0, {}, std::move(outline.nodes)};
    std::vector<Openable> names;
    openables(root.children, {}, names);
    Levels levels;
    std::vector<NameDiagnostic> notices;
    std::vector<std::pair<int, int>> ranges;
    for (const auto& request : spec.requests) {
        if (request.path != file.path) continue;
        const auto range = sourceRange(request.target);
        if (range) {
            if (range->first < 1 || range->second < range->first || range->second > last)
                notices.push_back({"(range outside " + file.path + ": " + request.target + ")", false});
            else
                ranges.push_back(*range);
            continue;
        }
        const OutlineNode* selected = &root;
        if (!request.target.empty() && request.target != file.path) {
            const auto matched = resolve(names, {request.target}, notices);
            if (matched.empty()) continue;
            selected = *matched.begin();
        }
        const auto [at, _] = levels.try_emplace(selected, spec.level);
        const auto level = request.kind == FoldRequestKind::expand ? FoldLevel::full : request.level.value_or(more(at->second));
        at->second = std::max(at->second, level);
    }
    Ancestors ancestors;
    if (!levels.empty()) markAncestors(root, levels, ancestors);
    FoldPlan plan(outline.language == "python", levels, ancestors);
    plan.plan(root, spec.level);
    auto view = viewRows(std::move(lines), openSourceRanges(std::move(plan.ranges), ranges), file.path, file.revision, true);
    for (auto& notice : notices) view.rows.push_back({FoldRowKind::notice, std::move(notice.text)});
    if (outline.partial || outline.markerPartial) view.rows.push_back({FoldRowKind::notice, "(some fold targets are incomplete)"});
    return view;
}

}  // namespace

std::vector<FoldFileView> foldView(const DocumentSource& source, const std::vector<FileRef>& files, const FoldSpec& spec)
{
    const auto texts = source.read(files);
    std::vector<FoldFileView> views;
    views.reserve(files.size());
    for (std::size_t i = 0; i < files.size(); ++i) {
        FoldFileView filed{files[i], i < texts.size() ? texts[i].presence : Presence::unknown, {}};
        if (filed.presence == Presence::present) filed.view = planFile(filed.file, texts[i].text, spec);
        views.push_back(std::move(filed));
    }
    if (!spec.overlays.empty()) detail::placeFoldOverlays(views, spec);
    return views;
}

std::size_t foldViewCost(const FoldView& view)
{
    std::size_t bytes = 0;
    writeFoldRows(view, [&]<class... Args>(std::format_string<Args...> format, Args&&... args) {
        bytes += std::formatted_size(format, std::forward<Args>(args)...);
    });
    return bytes;
}

std::vector<ReadRequest> parseReadRequests(const std::string& reply)
{
    std::vector<ReadRequest> out;
    const auto frames = detail::frameReply(reply);
    if (!frames) return out;
    for (const auto& frame : *frames) {
        if (frame.kind != detail::ReplyKind::read) continue;
        std::istringstream in{std::string(frame.head)};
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

ReadAnswer readAnswer(const ReadRequest& r, const std::string& text, int maxLines)
{
    const auto lines = splitLines(text);
    int from = r.from, to = r.to;
    if (r.symbol.empty() && from == 0 && to == 0)
        return {"=== " + r.path + " outline (" + std::to_string(lines.size()) + " lines; bodies are folded: name LINES a-b or SYMBOL name to read one) ===\n" + sectionViewFor(r.path, text, {})};
    if (!r.symbol.empty()) {
        const auto outline = markerOutline(r.path, text);
        std::vector<Openable> all;
        openables(outline.nodes, {}, all);
        std::vector<NameDiagnostic> notes;
        const auto selected = resolve(all, {r.symbol}, notes);
        if (selected.empty()) {
            if (notes.empty() || !notes.front().ambiguous)
                return {"=== " + r.path + ": no function named '" + r.symbol + "' (use LINES a-b) ===\n"};
            return {renderFoldView({{{FoldRowKind::notice, std::move(notes.front().text)}}, {}})};
        }
        const OutlineNode& node = **selected.begin();
        from = node.kind == "region" ? node.first : node.nameLine;
        to = node.kind == "region" ? node.last : node.bodyTo + (outline.language == "python" ? 0 : 1);
    }
    const int last = static_cast<int>(lines.size());
    if (from < 1 || to < from || from > last || maxLines < 1) return {"=== " + r.path + ": lines " + std::to_string(r.from) + "-" + std::to_string(r.to) + " do not exist (the file has " + std::to_string(lines.size()) + " lines) ===\n"};
    to = std::min(to, from + (std::min(maxLines, last - from + 1) - 1));
    FoldView view;
    view.rows.push_back({FoldRowKind::notice, "=== " + r.path + " lines " + std::to_string(from) + "-" + std::to_string(to) + " ==="});
    for (int k = from; k <= to; ++k)
        view.rows.push_back({FoldRowKind::source, lines[static_cast<std::size_t>(k) - 1], k});
    return {renderFoldView(view), from, to};
}


ReadAnswer readAnswer(const ReadRequest& request, const std::string& text, bool, int maxLines)
{
    return readAnswer(request, text, maxLines);
}

std::string answerRead(const ReadRequest& request, const std::string& text, int maxLines)
{
    return readAnswer(request, text, maxLines).text;
}

std::string answerRead(const ReadRequest& request, const std::string& text, bool, int maxLines)
{
    return answerRead(request, text, maxLines);
}

}  // namespace sub0canvas
