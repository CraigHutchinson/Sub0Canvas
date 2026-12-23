#include "sub0canvas/fold_budget.hpp"
#include "sub0canvas/outline.hpp"

#include "fold_labels.hpp"
#include "sub0canvas/markers.hpp"

#include "fold_floor.hpp"
#include "fold_focus.hpp"
#include "fold_overlays.hpp"
#include "fold_plan.hpp"
#include "reply_framing.hpp"
#include "scan.hpp"

#include <simdjson.h>

#include <algorithm>
#include <cctype>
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

bool worthFolding(int first, int last) { return first > 0 && last - first >= 2; }

/// The longest line a view shows.
constexpr std::size_t kViewLineLimit = 1000;
constexpr std::string_view kInvalidEncoding = "(source contains bytes outside UTF-8)";

/// One source line as the file has it, its CR dropped.
void appendSourceRow(FoldView& view, std::string text, int line, bool& invalidEncoding)
{
    if (text.ends_with('\r')) text.pop_back();
    if (line == 1 && text.starts_with(scan::kByteOrderMark)) text.erase(0, scan::kByteOrderMark.size());   // the file's encoding, not its text
    invalidEncoding |= !simdjson::validate_utf8(text.data(), text.size());
    view.rows.push_back({FoldRowKind::source, std::move(text), line});
}

struct Hidden { int from, to; std::string target, label; FoldLevel level = FoldLevel::names; };

FoldView viewRows(std::vector<std::string> lines, std::vector<Hidden> hidden, std::string_view path = {}, std::string_view revision = {}, int firstLine = 1)
{
    FoldView view;
    view.folds.reserve(hidden.size());
    std::size_t next = 0;
    bool invalidEncoding = false;
    if (lines.empty()) view.rows.push_back({FoldRowKind::notice, "(empty file)"});
    for (int line = firstLine; line - firstLine < static_cast<int>(lines.size()); ++line) {
        if (next < hidden.size() && line == hidden[next].from) {
            auto& h = hidden[next++];
            view.rows.push_back({FoldRowKind::fold, {}, 0, 0, view.folds.size()});
            view.folds.push_back({std::string(path), std::string(revision), std::move(h.target), std::move(h.label), h.from, h.to, h.level});
            line = h.to;
            continue;
        }
        auto& source = lines[static_cast<std::size_t>(line - firstLine)];
        if (source.size() > kViewLineLimit) {   // a generated or minified line is left out whole, never cut part-way; a READ of it returns it
            view.rows.push_back({FoldRowKind::fold, {}, 0, 0, view.folds.size()});
            const auto address = std::format("{}-{}", line, line);
            view.folds.push_back({std::string(path), std::string(revision), address,
                                  std::format("one line of {} bytes: READ LINES {}", source.size(), address), line, line, FoldLevel::line});
            continue;
        }
        appendSourceRow(view, std::move(source), line, invalidEncoding);
    }
    if (invalidEncoding) view.rows.push_back({FoldRowKind::notice, std::string(kInvalidEncoding)});
    return view;
}

int beforeCloser(int last, int closer)
{
    return closer > 0 ? closer - 1 : last;
}

Outline foldTargets(std::string_view path, std::string_view text)
{
    return nestInMarkerRegions(defaultLanguages().outline(path, text, OutlineDetail::foldTargets), text, path);
}

std::vector<Hidden> closedBodies(const std::vector<FoldRegion>& regions, const std::vector<bool>& open)
{
    std::vector<Hidden> hidden;
    for (std::size_t i = 0; i < regions.size(); ++i) {
        const auto& region = regions[i];
        const int last = beforeCloser(region.bodyTo, region.closer);
        if (!open[i] && worthFolding(region.bodyFrom, last)) hidden.push_back({region.bodyFrom, last, region.name, region.localName()});
    }
    return hidden;
}

std::size_t sourceRowSize(int number, std::string_view text)
{
    char digits[16];
    const auto width = static_cast<std::size_t>(std::to_chars(digits, digits + sizeof(digits), number).ptr - digits);
    return std::max<std::size_t>(4, width) + 3 + text.size();
}

std::string singleLine(std::string text)
{
    for (char& byte : text)
        if (byte == '\r' || byte == '\n') byte = ' ';
    return text;
}

template<class Write>
void writeOverlayRow(const FoldRow& row, Write write)
{
    if (!row.annotation) {
        if (row.count > 0) write("      ! +{} more\n", row.count);
        else write("{}\n", row.text);
        return;
    }
    const auto& item = *row.annotation;
    if (row.kind == FoldRowKind::overlayFooter) {
        if (item.reference)
            write("      ~ {} {} {} line {}\n", item.address, singleLine(item.reference->path), singleLine(item.reference->revision), item.line);
        else
            write("      ~ {} (no anchor)\n", item.address);
        return;
    }
    write("      {} {}", item.moved ? '?' : '!', item.address);
    if (item.repeated && !item.moved) {
        write(" again\n");
        return;
    }
    if (!item.repeated) write(" {}", singleLine(item.kind));
    write(" {}", item.line);
    if (item.endLine > item.line) write("-{}", item.endLine);
    if (item.column > 0) write(":{}", item.column);
    if (item.reference) {
        write(" ({} line {})", singleLine(item.reference->revision), item.oldLine);
        if (!item.reference->path.empty()) write(" {}", singleLine(item.reference->path));
    }
    if (item.repeated) write(" again\n");
    else write(" {}\n", singleLine(item.title));
}

template<class Write>
void writeFoldRecord(const FoldRecord& fold, Write write, const FoldTextOptions& options)
{
    if (options.format == FoldTextFormat::ranges) {
        write("{}-{}|", fold.first, fold.last);
        if (!fold.label.empty()) write(" {}", fold.label);
    } else {
        write("      ... ({} lines folded: {}-{}", fold.last - fold.first + 1, fold.first, fold.last);
        if (!fold.label.empty()) write("; {}", fold.label);
    }
    for (const auto& count : fold.overlayCounts) {
        write("; {}:", count.layer);
        for (const auto& address : count.addresses) write(" {}", address);
        if (count.total > count.addresses.size()) write(" +{}", count.total - count.addresses.size());
    }
    if (options.format == FoldTextFormat::ranges) write("\n");
    else write(")\n");
}

template<class Write>
void writeFoldRow(const FoldView& view, const FoldRow& row, Write write, const FoldTextOptions& options = {})
{
    switch (row.kind) {
    case FoldRowKind::source:
    case FoldRowKind::changed:
        if (row.kind == FoldRowKind::changed || options.lineNumbers == FoldLineNumbers::all ||
            (options.lineNumbers == FoldLineNumbers::nonWhitespace && row.text.find_first_not_of(" \t\r\v\f") != row.text.npos))
            write("{:4}|{}{}\n", row.number, row.kind == FoldRowKind::changed ? '+' : ' ', row.text);
        else write("{}\n", row.text);
        break;
    case FoldRowKind::fold:
        writeFoldRecord(view.folds.at(row.foldIndex), write, options);
        break;
    case FoldRowKind::unchanged:
        write("      ... ({} lines)\n", row.count);
        break;
    case FoldRowKind::removed:
        write("      - ({} removed)\n", row.count);
        break;
    case FoldRowKind::notice:
    case FoldRowKind::request:
    case FoldRowKind::tree:
        write("{}\n", row.text);
        break;
    case FoldRowKind::overlay:
    case FoldRowKind::overlayFooter:
        writeOverlayRow(row, write);
        break;
    }
}

template<class Write>
void writeFoldRows(const FoldView& view, Write write, const FoldTextOptions& options = {})
{
    for (const auto& row : view.rows) writeFoldRow(view, row, write, options);
}

}  // namespace

std::string renderFoldView(const FoldView& view, const FoldTextOptions& options)
{
    std::string out;
    writeFoldRows(view, [&]<class... Args>(std::format_string<Args...> format, Args&&... args) {
        std::format_to(std::back_inserter(out), format, std::forward<Args>(args)...);
    }, options);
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

void FoldEchoWindow::remember(std::string path, FoldEchoes echoes)
{
    auto& views = recent_[std::move(path)];
    views.push_front(std::move(echoes));
    if (views.size() > 4) views.pop_back();
}

FoldEchoes FoldEchoWindow::forPath(std::string_view path) const
{
    FoldEchoes out;
    if (const auto at = recent_.find(path); at != recent_.end())
        for (const auto& view : at->second) out.insert(view.begin(), view.end());
    return out;
}

namespace {

void extractRegions(const std::vector<OutlineNode>& nodes, bool all, std::vector<FoldRegion>& out)
{
    for (const auto& node : nodes) {
        if (!isFunctionKind(node.kind)) {
            extractRegions(node.children, all, out);
            continue;
        }
        if (all || node.bodyTo > node.bodyFrom)
            out.push_back({node.nameLine, node.bodyFrom, node.bodyTo, node.qualifiedName, node.first, node.closer, node.name != node.qualifiedName ? node.name : std::string{}});
    }
}

}  // namespace

std::vector<FoldRegion> foldRegionsOf(const Outline& outline, bool all)
{
    std::vector<FoldRegion> out;
    out.reserve(outline.nodes.size());
    extractRegions(outline.nodes, all, out);
    return out;
}

std::vector<FoldRegion> foldRegionsFor(std::string_view path, const std::string& text, bool all)
{
    return foldRegionsOf(foldTargets(path, text), all);
}

std::string foldedViewFor(std::string_view path, const std::string& text, const std::vector<int>& focus, std::size_t budget, FoldEchoes* echoes)
{
    const auto render = [echoes](const FoldView& view) {
        if (echoes) collectFoldEchoes(view, *echoes);
        return renderFoldView(view);
    };
    auto lines = splitLines(text);
    const auto rowSize = [&](std::size_t i) { return sourceRowSize(static_cast<int>(i) + 1, lines[i]); };
    std::size_t fullSize = 0;
    for (std::size_t i = 0; i < lines.size(); ++i) fullSize += rowSize(i);
    if (fullSize <= budget) return render(viewRows(std::move(lines), {}));
    auto regions = foldRegionsFor(path, text);
    std::erase_if(regions, [](const FoldRegion& r) { return !worthFolding(r.bodyFrom, beforeCloser(r.bodyTo, r.closer)); });
    // Regions holding a focus line stay open (nearest to the failure first) while the budget allows.
    std::vector<bool> open(regions.size(), false);
    std::size_t used = 0;
    {   // the size of the view with everything folded
        std::vector<bool> folded(lines.size(), false);
        for (const auto& r : regions) for (int k = r.bodyFrom; k <= beforeCloser(r.bodyTo, r.closer); ++k) folded[static_cast<std::size_t>(k) - 1] = true;
        for (std::size_t i = 0; i < lines.size(); ++i) used += folded[i] ? 0 : rowSize(i);
        used += regions.size() * 60;
    }
    for (std::size_t r = 0; r < regions.size(); ++r) {
        if (open[r]) continue;
        bool has = false;
        for (int f : focus) if (f >= regions[r].first && f <= regions[r].bodyTo + 1) has = true;
        if (!has) continue;
        std::size_t cost = 0;
        for (int k = regions[r].bodyFrom; k <= beforeCloser(regions[r].bodyTo, regions[r].closer); ++k) cost += rowSize(static_cast<std::size_t>(k) - 1);
        if (used + cost <= budget) { open[r] = true; used += cost; }
    }
    auto view = viewRows(std::move(lines), closedBodies(regions, open));
    view.rows.push_back({FoldRowKind::request,
                         "(folded regions hide their lines: ask for them with  === READ: <path> LINES a-b ===  or  === READ: <path> SYMBOL name ===  )"});
    return render(view);
}

namespace {

/// A node a name may open, together with its file-relative address.
struct Openable { const OutlineNode* node; std::string address, region; std::optional<std::size_t> parent; bool numbered = false; };

/// A name as an address writes it, with `/` between its scopes (FOLDING.md 14.4). A separator inside brackets belongs to its segment, and an
/// `operator` segment takes the rest, since the symbol may be the separator or `/` itself.
std::string sourceAddress(std::string_view name, std::string_view separator)
{
    if (separator.empty()) return std::string(name);
    const auto word = [](char c) { return c == '_' || std::isalnum(static_cast<unsigned char>(c)); };
    std::string out;
    int depth = 0;
    bool segment = true;
    for (std::size_t pos = 0; pos < name.size();) {
        const auto rest = name.substr(pos);
        if (segment && rest.starts_with("operator") && (rest.size() == 8 || !word(rest[8]))) return out += rest;
        segment = false;
        if (depth == 0 && rest.starts_with(separator)) {
            out += '/';
            pos += separator.size();
            segment = true;
            continue;
        }
        if (rest.front() == '(' || rest.front() == '[') ++depth;
        else if (depth > 0 && (rest.front() == ')' || rest.front() == ']')) --depth;
        out += rest.front();
        ++pos;
    }
    return out;
}

std::string joinAddress(std::string_view prefix, std::string_view name)
{
    return prefix.empty() ? std::string(name) : std::string(prefix) + "/" + std::string(name);
}

void appendOpenables(const std::vector<OutlineNode>& nodes, const std::string& parent, const std::string& region,
                     std::vector<Openable>& out, std::optional<std::size_t> parentIndex = std::nullopt)
{
    for (const OutlineNode& node : nodes) {
        const bool unnamed = node.qualifiedName.empty();
        auto address = unnamed ? std::format("{}-{}", node.first, node.last) : sourceAddress(node.qualifiedName, node.separator);
        if (!unnamed && !parent.empty() && !address.starts_with(parent + "/"))
            address = joinAddress(parent, node.name);
        const auto index = out.size();
        out.push_back({&node, address, region, parentIndex});
        appendOpenables(node.children, node.kind == "access" || node.kind == "control" ? parent : address,   // neither opens a scope
                        node.kind == "region" ? node.name : region, out, index);
    }
}

std::vector<Openable> openables(const std::vector<OutlineNode>& nodes)
{
    std::vector<Openable> out;
    appendOpenables(nodes, {}, {}, out);
    std::map<std::string_view, std::size_t> counts;
    for (const auto& entry : out) ++counts[entry.address];
    // Collect collisions before changing the strings that back the count keys.
    std::vector<Openable*> duplicates;
    for (auto& entry : out)
        if (counts.at(entry.address) > 1) duplicates.push_back(&entry);
    counts.clear();
    for (auto* entry : duplicates) {
        entry->address += std::format("@{}", entry->node->nameLine);
        entry->numbered = true;
    }
    return out;
}

using Addresses = std::map<const OutlineNode*, std::string_view>;

Addresses indexAddresses(const std::vector<Openable>& all)
{
    Addresses out;
    for (const auto& entry : all) out.emplace(entry.node, entry.address);
    return out;
}

std::optional<std::string_view> localAddress(std::string_view path, std::string_view address)
{
    if (address.starts_with(path) && address.size() > path.size() && address[path.size()] == '#') return address.substr(path.size() + 1);
    const auto separator = address.find('#');
    if (separator == address.npos || separator == 0) return address;   // leading # can be part of a target
    if (address.substr(0, separator) != path) return std::nullopt;
    return address.substr(separator + 1);
}

struct NameDiagnostic { std::string text; bool ambiguous; };

/// The entries a name picks: those it states in full (an address or a whole qualified name), else those whose end or leaf it is. With `everyMatch` all
/// of them are wanted, unless the name states one line.
std::vector<const Openable*> fitting(const std::vector<Openable>& all, std::string_view name, std::string_view path, bool everyMatch)
{
    std::vector<const Openable*> fits, exact;
    const auto local = localAddress(path, name);
    if (!local) return fits;
    for (const Openable& entry : all) {
        const auto& node = *entry.node;
        const auto normalized = sourceAddress(*local, node.separator);   // a name may be written as its language writes it
        const bool region = node.kind == "region";
        const auto qualified = region || node.qualifiedName.empty() ? std::string{} : sourceAddress(node.qualifiedName, node.separator);
        if (entry.address == normalized || (!qualified.empty() && qualified == normalized)) exact.push_back(&entry);
        const auto ends = [&](const std::string& full) {
            return full.size() > normalized.size() && full.ends_with(normalized) && full[full.size() - normalized.size() - 1] == '/';
        };
        const auto line = entry.numbered ? entry.address.rfind('@') : entry.address.npos;   // an `@` a name holds is part of it
        if ((!region && node.name == *local) || node.qualifiedName == *local || ends(entry.address) || ends(qualified) ||
            (entry.numbered && entry.address.substr(0, line) == normalized) ||
            (!entry.region.empty() && !region &&
             (joinAddress(entry.region, node.name) == *local || joinAddress(entry.region, node.qualifiedName) == *local)))
            fits.push_back(&entry);
    }
    if (!exact.empty() && (!everyMatch || name.contains('@') || fits.empty())) fits = std::move(exact);
    return fits;
}

/// The nodes `names` open: by region name, function name, qualified name or `region/function`. A name that fits several opens none and is said so,
/// unless `everyMatch` asks for all of them.
std::set<const OutlineNode*> resolve(const std::vector<Openable>& all, const std::vector<std::string>& names,
                                         std::vector<NameDiagnostic>& notes, std::string_view path, bool everyMatch = false)
{
    std::set<const OutlineNode*> out;
    for (const std::string& name : names) {
        const auto fits = fitting(all, name, path, everyMatch);
        if (fits.size() == 1 || (everyMatch && !fits.empty())) {
            for (const auto* fit : fits) out.insert(fit->node);
            continue;
        }
        auto note = "(" + (fits.empty() ? "nothing is named '" + name + "'" : "'" + name + "' names more than one: ");
        for (std::size_t i = 0; i < fits.size(); ++i) note += (i ? ", " : "") + fits[i]->address;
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

void hide(const std::vector<OutlineNode>& nodes, const std::set<const OutlineNode*>& open, const std::string& within, const Addresses& addresses, std::vector<Hidden>& out)
{
    const auto fold = [&](int from, int to, std::string target, std::string label) {
        if (worthFolding(from, to)) out.push_back({from, to, std::move(target), std::move(label)});
    };
    for (const OutlineNode& n : nodes) {
        if (open.contains(&n)) continue;
        if (n.kind != "region") {
            if (!within.empty() && hasFoldableBody(n.kind))
                fold(n.bodyFrom, beforeCloser(n.bodyTo, n.closer), std::string(addresses.at(&n)), n.name);
            else hide(n.children, open, within, addresses, out);
        } else if (holdsOpen(n, open)) {
            hide(n.children, open, n.name, addresses, out);
        } else {
            fold(n.first, n.last, std::string(addresses.at(&n)), regionLabel(n));
        }
    }
}

}  // namespace

std::string sectionViewFor(std::string_view path, const std::string& text, const std::vector<std::string>& openSymbols)
{
    const auto outline = foldTargets(path, text);
    const auto regions = foldRegionsOf(outline);
    std::vector<bool> open(regions.size(), false);
    std::vector<NameDiagnostic> notes;
    if (!openSymbols.empty()) {
        const auto all = openables(outline.nodes);
        const auto selected = resolve(all, openSymbols, notes, path, true);   // an owner opens its function by name, which another class or overload may share
        for (std::size_t i = 0; i < regions.size(); ++i) {
            const auto& region = regions[i];
            open[i] = std::ranges::any_of(selected, [&](const OutlineNode* node) {
                return node->nameLine == region.first && node->qualifiedName == region.name;
            });
        }
    }
    auto view = viewRows(splitLines(text), closedBodies(regions, open));
    for (auto& note : notes) view.rows.push_back({FoldRowKind::notice, std::move(note.text)});
    return renderFoldView(view);
}

std::string regionView(const std::string& path, const std::string& text, const std::vector<std::string>& open)
{
    const std::string file(path);
    const Outline outline = foldTargets(path, text);
    const auto all = openables(outline.nodes);
    std::vector<NameDiagnostic> notes;
    std::vector<Hidden> hidden;
    hide(outline.nodes, resolve(all, open, notes, path), {}, indexAddresses(all), hidden);
    auto view = viewRows(splitLines(text), std::move(hidden), path);
    for (auto& note : notes) view.rows.push_back({FoldRowKind::notice, std::move(note.text)});
    if (outline.markerPartial)
        view.rows.push_back({FoldRowKind::notice, "(the region markers are unbalanced, repeated or out of place: some regions may be missing)"});
    if (!view.folds.empty())
        view.rows.push_back({FoldRowKind::request, "(to open a fold:  === READ: " + file + " SYMBOL <name> ===  )"});
    return renderFoldView(view);
}

namespace {

using Levels = std::map<const OutlineNode*, FoldLevel>;
using Ancestors = std::set<const OutlineNode*>;

FoldLevel more(FoldLevel level)
{
    if (level == FoldLevel::full) return level;
    return static_cast<FoldLevel>(static_cast<int>(level) + 1);
}

struct DescendantState { bool selected, reveals; };

DescendantState markAncestors(const OutlineNode& node, const Levels& selected, const Ancestors& independent,
                              Ancestors& ancestors, Ancestors& reveals)
{
    DescendantState below{false, false};
    for (const auto& child : node.children) {
        const auto state = markAncestors(child, selected, independent, ancestors, reveals);
        below.selected |= state.selected;
        below.reveals |= state.reveals;
    }
    if (below.selected) ancestors.insert(&node);
    if (below.reveals && !independent.contains(&node)) reveals.insert(&node);
    const bool here = selected.contains(&node);
    return {below.selected || here, (below.reveals || (here && !independent.contains(&node))) && !independent.contains(&node)};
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

/// The row of a fold over `node` itself: what it is, then at one line a few of its definitions and what else it holds, and at more all of both.
std::string foldLabel(const OutlineNode& node, FoldLevel level, const std::vector<std::string>& lines, std::string_view language)
{
    if (hasFoldableBody(node.kind) || node.kind == "declaration") return node.name;
    std::string label = node.kind == "control" ? node.name : node.kind + " " + node.name;
    if (node.kind == "access") level = std::max(level, FoldLevel::names);
    const bool file = node.kind == "file";
    std::vector<detail::Definition> found;
    detail::definitions(node.children, found);
    for (const auto& member : node.members) found.push_back({member.kind, member.name, node.separator});
    std::vector<detail::PlainItem> plain;
    if (file) {   // what the file includes, imports and defines: every line outside its definitions
        int cursor = node.first;
        for (const auto& child : node.children) {
            if (child.kind == "boilerplate") continue;
            detail::plainItems(lines, cursor, child.first - 1, language, plain);
            cursor = std::max(cursor, child.last + 1);
        }
        detail::plainItems(lines, cursor, node.last, language, plain);
    }
    const bool line = level == FoldLevel::line;
    const auto names = detail::listedNames(std::move(found), file ? std::string_view{} : std::string_view(node.qualifiedName),
                                           line ? detail::kLineDefinitions : detail::kMaxNames, line ? detail::kMaxLineBytes : detail::kMaxNamesBytes, !line);
    const auto items = line ? detail::countedItems(plain) : detail::expandedItems(plain);
    const auto& first = line ? names : items;
    const auto& second = line ? items : names;
    if (!first.empty()) label += ": " + first;
    if (!second.empty()) label += (first.empty() ? ": " : "; ") + second;
    if (file && first.empty() && second.empty()) {   // nothing to name: say what its first line says
        for (int number = node.first; number <= node.last; ++number)
            if (const auto text = detail::trimmedLine(lines[static_cast<std::size_t>(number - 1)]); !text.empty())
                return label + ": " + scan::excerpt(text, detail::kMaxItemBytes);
        label += ": blank";
    }
    return label;
}

/// The row of lines `[from, to]` that hold no definition, such as an include block: what they hold, else their first line of text.
std::string gapLabel(const OutlineNode& owner, int from, int to, const std::vector<std::string>& lines, std::string_view language)
{
    std::vector<detail::PlainItem> plain;
    detail::plainItems(lines, from, to, language, plain);
    if (!plain.empty()) return detail::expandedItems(plain);
    bool blank = true;
    for (int number = from; number <= to; ++number) {
        const auto text = detail::trimmedLine(lines[static_cast<std::size_t>(number - 1)]);
        blank = blank && text.empty();
        if (text.find_first_not_of("{}()[];,/* \t") != text.npos) return scan::excerpt(text, detail::kMaxItemBytes);
    }
    return blank ? "blank" : owner.kind + " " + owner.name;
}

bool ownsScope(const OutlineNode& scope, const OutlineNode& candidate)
{
    auto* current = &scope;
    while (current != &candidate) {
        const auto child = std::ranges::lower_bound(current->children, candidate.first, {}, &OutlineNode::last);
        if (child == current->children.end() || child->first > candidate.first || child->last < candidate.last) return false;
        current = &*child;
    }
    return true;
}

class FoldPlan
{
public:
    FoldPlan(const Levels& levels, const Ancestors& ancestors, const Ancestors& reveals, const Ancestors& summaries,
             const Addresses& addresses, std::size_t autoExpandBodyLines, const std::vector<std::string>& lines, std::string_view language)
        : lines_(lines), language_(language), levels_(levels), ancestors_(ancestors), reveals_(reveals), summaries_(summaries), addresses_(addresses),
          autoExpandBodyLines_(autoExpandBodyLines)
    {
    }

    void plan(const OutlineNode& node, FoldLevel parentLevel)
    {
        auto level = parentLevel;
        if (const auto selected = levels_.find(&node); selected != levels_.end())
            level = summaries_.contains(&node) ? selected->second : std::max(level, selected->second);
        if (reveals_.contains(&node)) level = std::max(level, FoldLevel::signatures);
        if (observed) observed->emplace(&node, level);
        if (level == FoldLevel::full) {
            if (ancestors_.contains(&node))
                for (const auto& child : node.children) plan(child, FoldLevel::full);
            return;
        }
        if (level == FoldLevel::line) {
            hide(node, node.first, node.last, level, true);
            return;
        }

        if (hasFoldableBody(node.kind)) {
            const int last = beforeCloser(node.bodyTo, node.closer);
            int cursor = std::max(node.bodyFrom, node.nameLine + 1);
            if (cursor > last) return;
            if (static_cast<std::size_t>(last - cursor + 1) <= autoExpandBodyLines_) {
                if (ancestors_.contains(&node))
                    for (const auto& child : node.children) plan(child, FoldLevel::full);
                return;
            }
            for (const auto& child : node.children) {
                if (child.first < cursor || child.last > last) continue;
                if (level < FoldLevel::declarations && !ancestors_.contains(&child) && !levels_.contains(&child)) continue;
                hide(node, cursor, child.first - 1, level, true);
                plan(child, FoldLevel::names);
                cursor = child.last + 1;
            }
            hide(node, cursor, last, level, true);
            return;
        }
        if (level == FoldLevel::names) {
            hide(node, node.first, node.last, level);
            return;
        }
        if (level == FoldLevel::declarations) {
            const auto childLevel = node.kind == "heading" ? FoldLevel::names : level;
            for (const auto& child : node.children) plan(child, childLevel);
            return;
        }

        int cursor = node.first + 1;   // a container retains its first and last lines at signature detail
        for (const auto& child : node.children) {
            hide(node, cursor, child.first - 1, level, false, true);
            plan(child, FoldLevel::names);
            cursor = child.last + 1;
        }
        hide(node, cursor, beforeCloser(node.last, node.closer), level, false, !node.children.empty());
    }

    std::vector<Hidden> ranges;
    Levels* observed = nullptr;

private:
    /// `gap`: the lines are between the node's children, so its label does not list them.
    void hide(const OutlineNode& node, int first, int last, FoldLevel level, bool allowShort = false, bool gap = false)
    {
        // A file's lines that only close scopes say nothing a marker could: they join a fold that runs into them, else they print.
        if (gap && node.kind == "file" && closesOnly(first, last)) {
            if (!ranges.empty() && ranges.back().to + 1 == first) ranges.back().to = last;
            return;
        }
        if ((allowShort && first > 0 && first <= last) || worthFolding(first, last))
            // Part of an include block is labelled with the whole block, so no part of it reads as stray text.
            ranges.push_back({first, last, std::string(addresses_.at(&node)),
                              node.kind == "boilerplate" ? gapLabel(node, node.first, node.last, lines_, language_)
                              : gap                      ? gapLabel(node, first, last, lines_, language_)
                                                         : foldLabel(node, level, lines_, language_), level});
    }

    /// Whether lines `[from, to]` hold a closing delimiter and otherwise nothing but delimiters and blanks.
    [[nodiscard]] bool closesOnly(int from, int to) const
    {
        bool closes = false;
        for (int number = from; number <= to; ++number) {
            const auto text = detail::trimmedLine(lines_[static_cast<std::size_t>(number - 1)]);
            if (text.find_first_not_of("{}()[];,/* \t") != text.npos) return false;
            closes = closes || text.find_first_of("})]") != text.npos;
        }
        return closes;
    }

    const std::vector<std::string>& lines_;
    std::string_view language_;

    const Levels& levels_;
    const Ancestors& ancestors_;
    const Ancestors& reveals_;
    const Ancestors& summaries_;
    const Addresses& addresses_;
    std::size_t autoExpandBodyLines_;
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
        if (next == open.size() || open[next].first > fold.to) {
            out.push_back(std::move(fold));
            continue;
        }
        int cursor = fold.from;
        for (std::size_t i = next; i < open.size() && open[i].first <= fold.to; ++i) {
            if (worthFolding(cursor, open[i].first - 1))
                out.push_back({cursor, open[i].first - 1, fold.target, fold.label, fold.level});
            if (open[i].second >= fold.to) {
                cursor = fold.to + 1;
                break;
            }
            cursor = std::max(cursor, open[i].second + 1);
        }
        if (worthFolding(cursor, fold.to)) {
            fold.from = cursor;
            out.push_back(std::move(fold));
        }
    }
    return out;
}

FoldStructure structureOf(const Outline& outline, std::string_view text)
{
    FoldStructure result{outline.language, outline.provider, static_cast<int>(scan::splitViews(text).size()),
                         outline.partial || outline.markerPartial, {}};
    result.support = outline.support;
    const auto targets = openables(outline.nodes);
    result.scopes.reserve(targets.size());
    for (const auto& target : targets) {
        const auto& node = *target.node;
        result.scopes.push_back({node.kind, node.name, target.address, node.first, node.nameLine, node.last, target.parent, {}, {}, node.wholeLines});
    }
    return result;
}

}  // namespace

namespace {
std::string fileBudgetNotice(bool minimum, std::size_t used, std::size_t budget, const FoldTextOptions& options)
{
    const auto unit = detail::costUnit(options);
    const auto one = unit.substr(0, unit.size() - 1);
    if (minimum) return std::format("(minimum summary needs {} {}; exceeds the {} {} view budget)", used, unit, budget, one);
    return std::format("(view reduced to {} {} for the {} {} view budget)", used, unit, budget, one);
}
}  // namespace

FoldView detail::planFoldFile(const FileRef& file, const std::string& text, const FoldSpec& spec, Outline outline,
                                 FoldStructure* structure, std::vector<FoldBudgetDemand>* demands, FoldBudgetAudit* audit,
                                 std::span<const OrderedFoldRequest> requests)
{
    auto lines = splitLines(text);
    const int last = static_cast<int>(lines.size());
    OutlineNode root{"file", file.path, file.path, 1, last, 1, 0, 0, {}, std::move(outline.nodes)};
    const auto names = openables(root.children);
    auto addresses = indexAddresses(names);
    addresses.emplace(&root, file.path);
    Levels levels;
    Ancestors summaries, independent;
    std::map<const OutlineNode*, FoldLevelResult> levelResults;
    if (structure) levelResults.emplace(&root, FoldLevelResult{spec.level});
    const auto rememberLevel = [&](const OutlineNode* node, FoldLevel level, FoldLevelOutcome outcome = FoldLevelOutcome::applied) {
        if (structure) levelResults.insert_or_assign(node, FoldLevelResult{level, {}, outcome});
    };
    std::map<const OutlineNode*, std::size_t> requestedScopes;
    std::vector<FoldBudgetDemand> requestedRanges;
    const bool trackDemands = spec.budget || demands;
    std::size_t requestOrder = 0;
    const auto protect = [&](const OutlineNode* node, FoldLevel level) {
        if (!trackDemands) return;
        if (level > FoldLevel::line) requestedScopes[node] = requestOrder;
        else requestedScopes.erase(node);
    };
    std::vector<NameDiagnostic> notices;
    std::vector<std::pair<int, int>> ranges;
    std::optional<std::size_t> fullFileBytes;
    auto baseLevel = spec.level;
    auto shortBodies = spec.autoExpandBodyLines;
    const auto planRanges = [&](Levels* observed = nullptr) {
        Ancestors ancestors, reveals;
        if (!levels.empty()) markAncestors(root, levels, independent, ancestors, reveals);
        FoldPlan plan(levels, ancestors, reveals, summaries, addresses, shortBodies, lines, outline.language);
        plan.observed = observed;
        plan.plan(root, baseLevel);
        return std::move(plan.ranges);
    };
    const auto logicalLevel = [&](const OutlineNode* node, const Levels& observed, const std::vector<Hidden>& folds) {
        if (const auto stored = levels.find(node); stored != levels.end() && summaries.contains(node)) return stored->second;
        if (const auto at = observed.find(node); at != observed.end()) return at->second;
        const auto hidden = std::ranges::lower_bound(folds, node->nameLine, {}, &Hidden::to);
        return hidden == folds.end() || hidden->from > node->nameLine ? FoldLevel::full : hidden->level;
    };
    const auto offsetLevel = [](FoldLevel base, int steps) {
        constexpr int low = static_cast<int>(FoldLevel::line), high = static_cast<int>(FoldLevel::full);
        return static_cast<FoldLevel>(std::clamp(static_cast<int>(base) + std::clamp(steps, -4, 4), low, high));
    };
    const auto sameRanges = [](const auto& left, const auto& right) {
        return std::ranges::equal(left, right, [](const auto& a, const auto& b) {
            return a.from == b.from && a.to == b.to && a.label == b.label;
        });
    };
    for (const auto& ordered : requests) {
        const auto& request = *ordered.request;
        requestOrder = ordered.order;
        if (request.kind == FoldRequestKind::adjust && request.steps == 0) continue;
        const bool stale = !request.revisionSeen.empty() && request.revisionSeen != file.revision;
        if (stale)
            notices.push_back({"(" + file.path + " changed since you looked: " + request.revisionSeen + " to " + file.revision + ")", false});
        const auto local = localAddress(file.path, request.target);
        auto range = local ? sourceRange(*local) : std::nullopt;
        if (range) {
            const bool mapped = stale && request.mappedRange && request.mappedRange->revision == file.revision;
            if (mapped) range = {request.mappedRange->first, request.mappedRange->last};
            if (request.kind == FoldRequestKind::summary || request.kind == FoldRequestKind::adjust) {
                notices.push_back({"(select a named scope to change its summary)", false});
            } else if (stale && !mapped) {
                notices.push_back({std::format("(stale range {} refused; current file range 1-{})", request.target, last), false});
            } else if (range->first < 1 || range->second < range->first || range->second > last) {
                notices.push_back({"(range outside " + file.path + ": " + request.target + ")", false});
            } else {
                ranges.push_back(*range);
                if (trackDemands) requestedRanges.push_back({range->first, range->second, requestOrder});
                for (const auto& openable : names) {
                    const auto& node = *openable.node;
                    if (hasFoldableBody(node.kind) &&
                        range->first <= node.last && range->second >= node.first) {
                        auto& level = levels[&node];
                        level = std::max(level, FoldLevel::signatures);
                    }
                }
            }
            continue;
        }
        if (request.kind == FoldRequestKind::revealRange) {
            notices.push_back({"(expected a source range such as 8-9)", false});
            continue;
        }
        const OutlineNode* selected = &root;
        if (!request.target.empty() && request.target != file.path) {
            const auto matched = resolve(names, {request.target}, notices, file.path);
            if (matched.empty()) continue;
            selected = *matched.begin();
        }
        const auto fullFileFits = [&] {
            if (selected != &root || !spec.budget) return true;
            if (!fullFileBytes) fullFileBytes = foldViewCost(viewRows(lines, {}), spec.textOptions);
            if (*fullFileBytes <= *spec.budget) return true;
            notices.push_back({std::format("(full file needs {} bytes; exceeds the {} byte view budget)", *fullFileBytes, *spec.budget), false});
            rememberLevel(&root, FoldLevel::full, FoldLevelOutcome::budgetRefused);
            return false;
        };
        const auto closeRanges = [&](const OutlineNode& scope) {
            std::vector<std::pair<int, int>> remaining;
            for (const auto& [first, end] : ranges) {
                if (end < scope.first || first > scope.last) remaining.emplace_back(first, end);
                else {
                    if (first < scope.first) remaining.emplace_back(first, scope.first - 1);
                    if (end > scope.last) remaining.emplace_back(scope.last + 1, end);
                }
            }
            ranges = std::move(remaining);
            if (requestedRanges.empty()) return;
            std::vector<FoldBudgetDemand> visible;
            for (const auto& entry : requestedRanges) {
                if (entry.last < scope.first || entry.first > scope.last) visible.push_back(entry);
                else {
                    if (entry.first < scope.first) visible.push_back({entry.first, scope.first - 1, entry.order});
                    if (entry.last > scope.last) visible.push_back({scope.last + 1, entry.last, entry.order});
                }
            }
            requestedRanges = std::move(visible);
        };
        if (request.apply != FoldApply::automatic) {
            if (request.kind != FoldRequestKind::summary && request.kind != FoldRequestKind::adjust) continue;
            std::vector<const OutlineNode*> targets;
            if (request.apply != FoldApply::children) targets.push_back(selected);
            if (request.apply == FoldApply::children)
                for (const auto& child : selected->children) targets.push_back(&child);
            if (request.apply == FoldApply::subtree)
                for (const auto& name : names)
                    if (name.node != selected && ownsScope(*selected, *name.node)) targets.push_back(name.node);

            Levels observed;
            const auto before = request.kind == FoldRequestKind::adjust && !request.referenceLevel ? planRanges(&observed) : std::vector<Hidden>{};
            std::vector<FoldLevel> levelsToSet;
            levelsToSet.reserve(targets.size());
            for (const auto* node : targets) {
                if (request.kind == FoldRequestKind::summary) levelsToSet.push_back(request.level.value_or(FoldLevel::line));
                else levelsToSet.push_back(offsetLevel(request.referenceLevel ? *request.referenceLevel : logicalLevel(node, observed, before), request.steps));
            }
            if (selected == &root && request.apply != FoldApply::children && !levelsToSet.empty() &&
                levelsToSet.front() == FoldLevel::full && !fullFileFits()) continue;
            for (std::size_t i = 0; i < targets.size(); ++i) {
                rememberLevel(targets[i], levelsToSet[i]);
                levels[targets[i]] = levelsToSet[i];
                summaries.insert(targets[i]);
                independent.insert(targets[i]);
                protect(targets[i], levelsToSet[i]);
            }
            if (!ranges.empty()) {
                if (request.apply == FoldApply::children) {
                    for (const auto* node : targets) closeRanges(*node);
                } else closeRanges(*selected);
            }
            continue;
        }
        if ((request.kind == FoldRequestKind::expand || request.level == FoldLevel::full) && !fullFileFits())
            continue;
        const auto inside = [&](const auto* node) { return ownsScope(*selected, *node); };
        const auto setSummary = [&](FoldLevel level) {
            std::erase_if(levels, [&](const auto& entry) { return inside(entry.first); });
            std::erase_if(summaries, inside);
            std::erase_if(independent, inside);
            if (structure) std::erase_if(levelResults, [&](const auto& entry) { return inside(entry.first); });
            rememberLevel(selected, level);
            if (!ranges.empty()) closeRanges(*selected);
            levels[selected] = level;
            summaries.insert(selected);
            if (trackDemands) std::erase_if(requestedScopes, [&](const auto& entry) { return inside(entry.first); });
            protect(selected, level);
        };
        if (request.kind == FoldRequestKind::summary) {
            setSummary(request.level.value_or(FoldLevel::line));
            continue;
        }
        if (request.kind == FoldRequestKind::adjust) {
            Levels observed;
            const auto before = request.referenceLevel ? std::vector<Hidden>{} : planRanges(&observed);
            const auto base = request.referenceLevel ? *request.referenceLevel : logicalLevel(selected, observed, before);
            const auto level = offsetLevel(base, request.steps);
            if (request.steps != 0 && (request.referenceLevel || level != base) &&
                (level != FoldLevel::full || fullFileFits())) setSummary(level);
            continue;
        }
        if (request.kind == FoldRequestKind::expand) {
            setSummary(FoldLevel::full);
            continue;
        }
        const auto before = planRanges();
        auto shown = spec.level;
        for (const auto& record : before)
            if (record.target == addresses.at(selected)) { shown = record.level; break; }
        const auto level = levels.try_emplace(selected, shown).first;
        if (request.level) {
            if (*request.level < level->second)
                notices.push_back({"(requested detail is below the shown level for " + std::string(addresses.at(selected)) + ")", false});
            else {
                level->second = *request.level;
                rememberLevel(selected, level->second);
                protect(selected, level->second);
            }
            continue;
        }
        const bool container = !selected->children.empty();
        const auto limit = container ? FoldLevel::declarations : FoldLevel::full;
        bool changed = false, blocked = false;
        while (level->second < limit) {
            const auto next = container && level->second < FoldLevel::signatures ? FoldLevel::signatures : more(level->second);
            if (next == FoldLevel::full && !fullFileFits()) { blocked = true; break; }
            level->second = next;
            if (!sameRanges(before, planRanges())) { changed = true; break; }
        }
        if (changed) {
            rememberLevel(selected, level->second);
            protect(selected, level->second);
        }
        if (!changed && !blocked) {
            const auto address = std::string(addresses.at(selected));
            notices.push_back({container && level->second < FoldLevel::full ?
                "(context is open for " + address + "; unfold a child or use Full unfold)" :
                "(already at full detail for " + address + ")", false});
        }
    }
    Levels observed;
    auto planned = planRanges(structure || spec.budget ? &observed : nullptr);
    const auto describe = [&](bool budgetReduced) {
        if (!structure) return;
        const auto fill = [&](auto& scope, const OutlineNode* node) {
            scope.level = logicalLevel(node, observed, planned);
            const auto request = levelResults.find(node);
            if (request == levelResults.end()) return;
            auto result = request->second;
            const auto grade = observed.find(node);
            if (grade != observed.end()) result.effective = grade->second;
            if (result.outcome == FoldLevelOutcome::applied) {
                if (budgetReduced && (!result.effective || *result.effective < result.requested))
                    result.outcome = FoldLevelOutcome::budgetReduced;
                else if (!result.effective)
                    result.outcome = FoldLevelOutcome::hiddenByAncestor;
            }
            scope.levelResult = result;
        };
        fill(*structure, &root);
        for (std::size_t i = 0; i < names.size(); ++i) fill(structure->scopes[i], names[i].node);
    };
    describe(false);
    const auto requested = spec.budget ? observed.at(&root) : spec.level;
    auto view = viewRows(lines, openSourceRanges(std::move(planned), ranges), file.path, file.revision);   // a budget plans again, from these lines
    for (const auto& [node, order] : requestedScopes)
        if (node->last >= node->first) requestedRanges.push_back({node->first, node->last, order});
    if (demands) *demands = requestedRanges;
    if (spec.budget && !requestedRanges.empty()) {
        FoldFileView candidate{file, Presence::present, std::move(view), {}, std::move(requestedRanges)};
        if (structure) candidate.structure = std::move(*structure);
        const auto fit = budgetFoldViews(std::span(&candidate, 1), *spec.budget, spec.textOptions, audit, spec.budgetPolicy);
        view = std::move(candidate.view);
        if (structure) *structure = std::move(*candidate.structure);
        if (fit.outcome == FoldBudgetOutcome::minimum)
            notices.push_back({fileBudgetNotice(true, fit.bytes, *spec.budget, spec.textOptions), false});
        else if (fit.outcome == FoldBudgetOutcome::reduced)
            notices.push_back({fileBudgetNotice(false, fit.bytes, *spec.budget, spec.textOptions), false});
    } else if (spec.budget) {
        const auto initialCost = foldViewCost(view, spec.textOptions);
        const bool retryLevel = !levels.empty() || !ranges.empty() || shortBodies > 0;
        auto next = static_cast<int>(requested) - (retryLevel ? 0 : 1);
        bool staged = false;
        const auto fit = fitFoldBudget(*spec.budget, initialCost, [&]() -> std::optional<std::size_t> {
            if (next < static_cast<int>(FoldLevel::line)) return std::nullopt;
            if (!staged) {
                levels.clear();
                summaries.clear();
                independent.clear();
                shortBodies = 0;
                staged = true;
            }
            baseLevel = static_cast<FoldLevel>(next--);
            observed.clear();
            planned = planRanges(structure ? &observed : nullptr);
            view = viewRows(splitLines(text), planned, file.path, file.revision);
            return foldViewCost(view, spec.textOptions);
        });
        if (staged) describe(true);
        if (audit) {
            *audit = {};
            audit->limit = *spec.budget;
            audit->requestedBytes = initialCost;
            audit->finalBytes = fit.bytes;
            audit->usedMinimum = fit.outcome == FoldBudgetOutcome::minimum;
        }
        if (fit.outcome != FoldBudgetOutcome::requested)
            notices.push_back({fileBudgetNotice(fit.outcome == FoldBudgetOutcome::minimum, fit.bytes, *spec.budget, spec.textOptions), false});
    }
    for (auto& notice : notices) view.rows.push_back({FoldRowKind::notice, std::move(notice.text)});
    if (outline.partial || outline.markerPartial) view.rows.push_back({FoldRowKind::notice, "(some fold targets are incomplete)"});
    // A view that asked for everything hides nothing, so how well the file is read does not matter to it.
    if (spec.level != FoldLevel::full && outline.support != OutlineSupport::tree)
        view.rows.push_back({FoldRowKind::notice, outline.support == OutlineSupport::legacy ? "(read by a legacy outliner)" : "(no outliner for this file: no code targets)"});
    return view;
}

std::vector<FoldScope> foldScopes(const Outline& foldTargets, std::string_view text)
{
    return structureOf(foldTargets, text).scopes;
}

FoldStructure foldStructure(std::string_view path, std::string_view text)
{
    return structureOf(foldTargets(path, text), text);
}

std::string blockTarget(std::span<const FoldScope> scopes, std::string_view name, int first, int last)
{
    const FoldScope* found = nullptr;
    bool several = false;
    for (const auto& scope : scopes) {
        if (scope.first != first || scope.last != last || scope.name != name) continue;
        several = found != nullptr;
        found = &scope;
    }
    if (found && !several && std::ranges::count(scopes, found->target, &FoldScope::target) == 1) return found->target;
    return std::format("{}-{}", first, last);
}

std::string blockReference(std::string_view path, std::string_view target, int first, int last, std::string_view revision)
{
    const auto address = std::format("{}#{}", path, target);
    // The fence is one tick longer than the longest run inside (CommonMark), with a space either side when there is one.
    std::size_t longest = 0, run = 0;
    for (const char c : address) longest = std::max(longest, run = c == '`' ? run + 1 : 0);
    const std::string fence(longest + 1, '`'), pad(longest ? 1 : 0, ' ');
    auto out = fence + pad + address + pad + fence;
    out += first == last ? std::format(" (line {}", first) : std::format(" (lines {}-{}", first, last);
    const bool objectId = (revision.size() == 40 || revision.size() == 64) &&
                          std::ranges::all_of(revision, [](unsigned char c) { return std::isxdigit(c) != 0; });
    // `worktree` is no revision to name: what it holds is committed nowhere.
    if (!revision.empty() && revision != "worktree") out += std::format(", rev {}", objectId ? revision.substr(0, 12) : revision);
    return out + ")";
}

namespace {
std::vector<FoldFileView> foldViewOnce(const DocumentSource& source, const std::vector<FileRef>& files, const FoldSpec& spec, FoldBudgetAudit* audit);
}  // namespace

std::vector<FoldFileView> foldView(const DocumentSource& source, const std::vector<FileRef>& files, const FoldSpec& spec, FoldBudgetAudit* audit)
{
    if (!spec.floor) return foldViewOnce(source, files, spec, audit);
    const detail::ReadOnceSource held(source);
    (void)held.read(files);   // one batch, whatever the probes then ask for
    std::set<std::string_view> viewed;
    for (const auto& file : files) viewed.insert(file.path);
    FoldSpec probe = spec;
    probe.floor.reset();
    probe.workspaceBudget.reset();   // a raise is judged as it would render, not after the budget pass has cut it back
    probe.requests.clear();
    probe.overlays.clear();   // records are not content, and one file probed alone would read the others' records as unplaced
    const auto bytesOf = [&](const std::vector<FileRef>& of, const FoldSpec& with) {
        std::size_t bytes = 0;
        for (const auto& file : foldViewOnce(held, of, with, nullptr)) bytes += foldViewCost(file.view, with.textOptions);
        return bytes;
    };
    FoldSpec unviewed = probe;   // what the view says of requests that name none of its files: the same at every probe
    for (const auto& request : spec.requests)
        if (!viewed.contains(request.path)) unviewed.requests.push_back(request);
    const std::size_t fixed = bytesOf({}, unviewed);
    std::map<std::pair<std::size_t, int>, std::size_t> known;   // (file, raised level or -1) to its bytes
    const auto cost = [&](const detail::RaisedLevels& raised) {
        std::size_t bytes = fixed;
        for (std::size_t i = 0; i < files.size(); ++i) {
            const auto level = raised.find(files[i].path);
            const auto [at, fresh] = known.try_emplace({i, level == raised.end() ? -1 : static_cast<int>(level->second)});
            if (fresh) {
                FoldSpec one = probe;
                for (const auto& request : spec.requests)
                    if (request.path == files[i].path) one.requests.push_back(request);
                if (level != raised.end()) one = detail::withRaised(std::move(one), {*level});
                at->second = bytesOf({files[i]}, one);
            }
            bytes += at->second;
        }
        return bytes;
    };
    std::vector<std::string> nearestFirst;
    for (auto& file : detail::byFocus(spec, files, held)) nearestFirst.push_back(std::move(file.path));
    return foldViewOnce(held, files, detail::raisedToFloor(spec, std::move(nearestFirst), cost), audit);
}

FoldSpec detail::withRaised(FoldSpec spec, const RaisedLevels& raised)
{
    std::vector<FoldRequest> fills;
    for (const auto& [path, level] : raised) fills.push_back({path, "", FoldRequestKind::summary, level});
    spec.requests.insert(spec.requests.begin(), fills.begin(), fills.end());
    return spec;
}

FoldSpec detail::raisedToFloor(const FoldSpec& spec, const std::vector<std::string>& paths, const std::function<std::size_t(const RaisedLevels&)>& cost)
{
    RaisedLevels raised;   // one raise per file: a later level replaces the earlier one
    std::size_t at = cost(raised);
    for (auto level = static_cast<int>(spec.level) + 1; level <= static_cast<int>(FoldLevel::full) && at < *spec.floor; ++level)
        for (const auto& path : paths) {
            if (at >= *spec.floor) break;
            auto trial = raised;
            trial[path] = static_cast<FoldLevel>(level);
            const std::size_t bytes = cost(trial);
            // More detail by definition, whatever its size: a fold's marker can be longer than the little it hides. Only the maximum refuses it.
            if (spec.workspaceBudget && bytes > *spec.workspaceBudget) continue;
            raised = std::move(trial);
            at = bytes;
        }
    FoldSpec out = withRaised(spec, raised);
    out.floor.reset();
    return out;
}

namespace {
/// The maximum with records over the view: their rows are paid from the same allowance. Content folds first; where the most folded content with every record
/// row is still over, records give up rows a line at a time and end as counts. A view nothing brings under says what it uses.
void fitWithOverlays(std::vector<FoldFileView>& views, const FoldSpec& spec, FoldBudgetAudit* audit)
{
    const std::size_t budget = *spec.workspaceBudget;
    struct Trial
    {
        std::vector<FoldFileView> views;
        std::size_t bytes = 0;
        bool reduced = false;
    };
    const auto attempt = [&](std::size_t content, std::size_t perLine) {
        Trial trial{views};
        trial.reduced = budgetFoldViews(trial.views, content, spec.textOptions, nullptr, spec.budgetPolicy).outcome != FoldBudgetOutcome::requested;
        detail::placeFoldOverlays(trial.views, spec, perLine);
        for (const auto& file : trial.views) trial.bytes += foldViewCost(file.view, spec.textOptions);
        return trial;
    };
    std::optional<Trial> chosen;
    std::size_t content = budget, perLine = spec.overlaysPerLine;
    for (;; --perLine) {
        if (auto whole = attempt(budget, perLine); whole.bytes <= budget) {
            content = budget;
            chosen = std::move(whole);
            break;
        }
        auto least = attempt(0, perLine);
        if (least.bytes <= budget) {
            // The most content that still fits with its records.
            std::size_t low = 0, high = budget;
            content = 0;
            chosen = std::move(least);
            while (high - low > 1) {
                const std::size_t mid = low + (high - low) / 2;
                if (auto trial = attempt(mid, perLine); trial.bytes <= budget) {
                    low = content = mid;
                    chosen = std::move(trial);
                } else high = mid;
            }
            break;
        }
        if (perLine == 0) {
            content = 0;
            chosen = std::move(least);
            break;
        }
    }
    if (audit) {
        auto again = views;
        (void)budgetFoldViews(again, content, spec.textOptions, audit, spec.budgetPolicy);
    }
    const bool said = chosen->reduced || perLine != spec.overlaysPerLine || chosen->bytes > budget;
    views = std::move(chosen->views);
    if (said && !views.empty()) views.front().view.rows.push_back({FoldRowKind::notice, detail::budgetNotice(budget, chosen->bytes, spec.textOptions)});
}

std::vector<FoldFileView> foldViewOnce(const DocumentSource& source, const std::vector<FileRef>& files, const FoldSpec& spec, FoldBudgetAudit* audit)
{
    const auto texts = source.read(files);
    std::map<std::string_view, std::vector<detail::OrderedFoldRequest>, std::less<>> requestsByPath;
    for (std::size_t i = 0; i < spec.requests.size(); ++i)
        requestsByPath[spec.requests[i].path].push_back({&spec.requests[i], i + 1});
    std::map<std::string_view, std::size_t, std::less<>> firstView;
    std::vector<FoldFileView> views;
    views.reserve(files.size());
    for (std::size_t i = 0; i < files.size(); ++i) {
        FoldFileView filed{files[i], i < texts.size() ? texts[i].presence : Presence::unknown, {}};
        if (filed.presence == Presence::present) {
            const auto& text = texts[i].text;
            auto outline = foldTargets(filed.file.path, text);
            if (spec.includeStructure) filed.structure = structureOf(outline, text);
            const auto requests = requestsByPath.find(filed.file.path);
            const auto batch = requests != requestsByPath.end() ?
                std::span<const detail::OrderedFoldRequest>(requests->second) : std::span<const detail::OrderedFoldRequest>{};
            filed.view = detail::planFoldFile(filed.file, text, spec, std::move(outline),
                                               filed.structure ? &*filed.structure : nullptr,
                                               spec.workspaceBudget || spec.includeBudgetDemands ? &filed.budgetDemands : nullptr,
                                               !spec.workspaceBudget && files.size() == 1 ? audit : nullptr, batch);
        }
        if (!requestsByPath.empty()) firstView.try_emplace(files[i].path, views.size());
        views.push_back(std::move(filed));
    }
    for (const auto& request : spec.requests) {
        const auto [at, inserted] = firstView.try_emplace(request.path, views.size());
        if (inserted) {
            FoldFileView missing{{request.revisionSeen, request.path}, Presence::unknown, {}};
            missing.view.rows.push_back({FoldRowKind::notice, "(" + request.path + " is not in the view)"});
            views.push_back(std::move(missing));
        } else {
            auto& file = views[at->second];
            if (file.presence != Presence::present && file.view.rows.empty())
                file.view.rows.push_back({FoldRowKind::notice, "(source unavailable for " + request.path + ")"});
        }
    }
    if (spec.workspaceBudget && !spec.overlays.empty()) {
        fitWithOverlays(views, spec, audit);
        return views;
    }
    if (spec.workspaceBudget) {
        const auto result = budgetFoldViews(views, *spec.workspaceBudget, spec.textOptions, audit, spec.budgetPolicy);
        if (result.outcome != FoldBudgetOutcome::requested && !views.empty())
            views.front().view.rows.push_back({FoldRowKind::notice, detail::budgetNotice(*spec.workspaceBudget, result.bytes, spec.textOptions)});
    }
    if (!spec.overlays.empty()) detail::placeFoldOverlays(views, spec, spec.overlaysPerLine);
    return views;
}
}  // namespace

std::string detail::budgetNotice(std::size_t budget, std::size_t used, const FoldTextOptions& options)
{
    const auto unit = costUnit(options);
    return std::format("{}{} {}; content uses {} {})", kBudgetNoticeStart, budget, unit, used, unit);
}

namespace {
/// The cost of what `emit` writes: its bytes, else the consumer's cost of each line.
template<class Emit>
std::size_t costOf(const FoldTextOptions& options, Emit emit)
{
    std::size_t total = 0;
    if (!options.cost) {
        emit([&]<class... Args>(std::format_string<Args...> format, Args&&... args) { total += std::formatted_size(format, std::forward<Args>(args)...); });
        return total;
    }
    std::string line;   // a line may be written in parts: it is priced whole
    emit([&]<class... Args>(std::format_string<Args...> format, Args&&... args) {
        std::format_to(std::back_inserter(line), format, std::forward<Args>(args)...);
        std::size_t from = 0;
        for (auto end = line.find('\n'); end != std::string::npos; end = line.find('\n', from = end + 1))
            total += options.cost(std::string_view(line).substr(from, end + 1 - from));
        line.erase(0, from);
    });
    if (!line.empty()) total += options.cost(line);
    return total;
}
}  // namespace

std::size_t detail::foldRowCost(const FoldView& view, const FoldRow& row, const FoldTextOptions& options)
{
    return costOf(options, [&](auto write) { writeFoldRow(view, row, write, options); });
}

std::size_t detail::foldRecordCost(const FoldRecord& record, const FoldTextOptions& options)
{
    return costOf(options, [&](auto write) { writeFoldRecord(record, write, options); });
}

std::size_t foldViewCost(const FoldView& view, const FoldTextOptions& options)
{
    return costOf(options, [&](auto write) { writeFoldRows(view, write, options); });
}

std::optional<std::size_t> foldTargetCost(const FileRef& file, const std::string& text, std::string_view target, FoldLevel level,
                                         std::size_t autoExpandBodyLines)
{
    auto lines = splitLines(text);
    if (target.empty() || target == file.path) {
        FoldSpec spec;
        spec.level = level;
        spec.autoExpandBodyLines = autoExpandBodyLines;
        return foldViewCost(detail::planFoldFile(file, text, spec, foldTargets(file.path, text)));
    }
    const auto outline = foldTargets(file.path, text);
    const auto entries = openables(outline.nodes);
    std::vector<NameDiagnostic> notices;
    const auto matched = resolve(entries, {std::string(target)}, notices, file.path);
    if (matched.empty()) return std::nullopt;
    const auto& node = **matched.begin();
    if (node.first < 1 || node.last < node.first || static_cast<std::size_t>(node.last) > lines.size()) return std::nullopt;
    const auto addresses = indexAddresses(entries);
    const Levels levels;
    const Ancestors ancestors;
    const Ancestors summaries;
    FoldPlan plan(levels, ancestors, ancestors, summaries, addresses, autoExpandBodyLines, lines, outline.language);
    plan.plan(node, level);
    lines.resize(static_cast<std::size_t>(node.last));
    lines.erase(lines.begin(), lines.begin() + (node.first - 1));
    return foldViewCost(viewRows(std::move(lines), std::move(plan.ranges), file.path, file.revision, node.first));
}

std::vector<ReadRequest> parseReadRequests(const std::string& reply)
{
    std::vector<ReadRequest> out;
    const auto frames = detail::frameReply(reply);
    if (!frames) return out;
    for (const auto& frame : *frames) {
        if (frame.kind != detail::ReplyKind::read) continue;
        std::string_view head = frame.head;
        ReadRequest r;
        std::string_view suffix, kind;
        if (head.starts_with('"')) {
            const auto quote = head.find('"', 1);
            if (quote == head.npos) continue;
            r.path = head.substr(1, quote - 1);
            suffix = head.substr(quote + 1);
            const auto start = suffix.find_first_not_of(" \t");
            suffix = start == suffix.npos ? std::string_view{} : suffix.substr(start);
        } else {
            auto split = head.npos;
            for (const std::string_view marker : {" LINES ", " LINE ", " SYMBOL "}) {
                const auto pos = head.rfind(marker);
                if (pos != head.npos && (split == head.npos || pos > split)) split = pos;
            }
            r.path = head.substr(0, split);
            if (split != head.npos) suffix = head.substr(split + 1);
            else if (head.find_first_of(" \t") != head.npos) continue;   // quote a bare path with spaces
        }
        if (r.path.empty()) continue;
        const auto space = suffix.find_first_of(" \t");
        kind = suffix.substr(0, space);
        const auto valueAt = space == suffix.npos ? suffix.npos : suffix.find_first_not_of(" \t", space);
        const auto value = valueAt == suffix.npos ? std::string_view{} : suffix.substr(valueAt);
        if (kind == "LINES" || kind == "LINE") {
            if (const auto range = sourceRange(value); range && kind == "LINES") {
                r.from = range->first;
                r.to = range->second;
            } else {
                if (value.empty()) continue;
                const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), r.from);
                if ( error != std::errc{} || end != value.data() + value.size()) continue;
                r.to = r.from;
            }
        } else if (kind == "SYMBOL" && !value.empty()) r.symbol = value;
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
        const auto outline = foldTargets(r.path, text);
        const auto all = openables(outline.nodes);
        std::vector<NameDiagnostic> notes;
        const auto selected = resolve(all, {r.symbol}, notes, r.path);
        if (selected.empty()) {
            if (notes.empty() || !notes.front().ambiguous)
                return {"=== " + r.path + ": no function named '" + r.symbol + "' (use LINES a-b) ===\n"};
            return {renderFoldView({{{FoldRowKind::notice, std::move(notes.front().text)}}, {}})};
        }
        const OutlineNode& node = **selected.begin();
        from = node.first;
        to = node.last;
    }
    const int last = static_cast<int>(lines.size());
    if (from < 1 || to < from || from > last || maxLines < 1) return {"=== " + r.path + ": lines " + std::to_string(r.from) + "-" + std::to_string(r.to) + " do not exist (the file has " + std::to_string(lines.size()) + " lines) ===\n"};
    to = std::min(to, from + (std::min(maxLines, last - from + 1) - 1));
    FoldView view;
    view.rows.push_back({FoldRowKind::notice, "=== " + r.path + " lines " + std::to_string(from) + "-" + std::to_string(to) + " ==="});
    bool invalidEncoding = false;
    for (int k = from; k <= to; ++k)
        appendSourceRow(view, lines[static_cast<std::size_t>(k) - 1], k, invalidEncoding);
    if (invalidEncoding) view.rows.push_back({FoldRowKind::notice, std::string(kInvalidEncoding)});
    return {renderFoldView(view), from, to};
}


std::string answerRead(const ReadRequest& request, const std::string& text, int maxLines)
{
    return readAnswer(request, text, maxLines).text;
}

std::vector<SymbolTarget> symbolTargets(const Outline& outline, std::string_view path, std::string_view symbol)
{
    std::vector<SymbolTarget> out;
    if (symbol.empty()) return out;
    auto all = openables(outline.nodes);
    std::erase_if(all, [](const Openable& entry) { return !isFunctionKind(entry.node->kind); });
    for (const auto* fit : fitting(all, symbol, path, false)) out.push_back({fit->address, fit->node});
    return out;
}

}  // namespace sub0canvas
