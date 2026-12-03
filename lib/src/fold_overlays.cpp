#include "fold_overlays.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <ranges>
#include <set>
#include <tuple>

namespace sub0canvas::detail {
namespace {

struct Site
{
    const FoldOverlayItem* record;
    const FoldOverlayAnchor* anchor;
    std::size_t layer;
    char prefix;
};

struct FileSites
{
    std::vector<Site> visible, stale;
    int lastLine = 0;
};

int lastSourceLine(const FoldView& view)
{
    for (const auto& row : view.rows | std::views::reverse) {
        if (row.kind == FoldRowKind::source) return row.number;
        if (row.kind == FoldRowKind::fold) return view.folds.at(row.foldIndex).last;
    }
    return 0;
}

int kindOrder(std::string_view kind)
{
    if (kind == "error") return 0;
    if (kind == "warning") return 1;
    if (kind == "test") return 2;
    return 3;
}

std::string singleLine(std::string value)
{
    for (char& ch : value)
        if (ch == '\r' || ch == '\n') ch = ' ';
    return value;
}

std::string address(const Site& site) { return std::format("{}{}", site.prefix, site.record->item.number); }

std::string showSite(const Site& site, bool first)
{
    const auto& p = *site.anchor;
    const auto& item = site.record->item;
    const bool moved = p.placement == FoldPlacement::moved;
    std::string text = std::format("      {} {}", moved ? '?' : '!', address(site));
    if (!first && !moved) return text + " again";
    if (first) text += std::format(" {}", singleLine(item.kind));
    text += std::format(" {}", p.line);
    if (p.endLine > p.line) text += std::format("-{}", p.endLine);
    if (p.column > 0) text += std::format(":{}", p.column);
    if (moved) {
        text += std::format(" ({} line {})", singleLine(p.oldFile.revision), p.oldLine);
        if (p.oldFile.path != p.file.path && !p.oldFile.path.empty()) text += " " + singleLine(p.oldFile.path);
    }
    return text + (first ? " " + singleLine(item.title) : " again");
}

void countHidden(FoldRecord& fold, std::vector<Site>::const_iterator first, std::vector<Site>::const_iterator last)
{
    constexpr std::size_t kAddressesPerLayer = 3;
    std::map<std::size_t, FoldOverlayCount> layers;
    std::set<const FoldOverlayItem*> counted;
    for (; first != last; ++first) {
        if (!counted.insert(first->record).second) continue;
        auto& group = layers[first->layer];
        if (group.total == 0) group.layer = singleLine(first->record->item.layer);
        if (group.total < kAddressesPerLayer) group.addresses.push_back(address(*first));
        ++group.total;
    }
    for (auto& [layer, group] : layers) fold.overlayCounts.push_back(std::move(group));
}

void insertRows(FoldView& view, FileSites& sites, std::size_t perLine, std::set<const FoldOverlayItem*>& shown)
{
    if (sites.visible.empty() && sites.stale.empty()) return;
    std::ranges::stable_sort(sites.visible, {}, [](const Site& site) {
        const auto& item = site.record->item;
        return std::tuple(site.anchor->line, site.layer, kindOrder(item.kind), site.anchor->column,
                          std::string_view(item.key), item.number);
    });
    auto rows = std::move(view.rows);
    view.rows.reserve(rows.size() + sites.visible.size() + sites.stale.size());
    auto next = sites.visible.cbegin();
    for (auto& row : rows) {
        view.rows.push_back(std::move(row));
        const auto& added = view.rows.back();
        if (next == sites.visible.cend()) continue;
        if (added.kind == FoldRowKind::fold) {
            auto& fold = view.folds.at(added.foldIndex);
            const auto first = next;
            while (next != sites.visible.cend() && next->anchor->line <= fold.last) ++next;
            if (first != next) countHidden(fold, first, next);
        } else if (added.kind == FoldRowKind::source) {
            const int line = added.number;
            std::size_t count = 0;
            while (next != sites.visible.cend() && next->anchor->line == line) {
                if (count < perLine)
                    view.rows.push_back({FoldRowKind::overlay, showSite(*next, shown.insert(next->record).second)});
                ++count;
                ++next;
            }
            if (count > perLine)
                view.rows.push_back({FoldRowKind::overlay, std::format("      ! +{} more", count - perLine)});
        }
    }
    for (const auto& site : sites.stale) {
        if (site.anchor == nullptr) {
            view.rows.push_back({FoldRowKind::overlayFooter, std::format("      ~ {} (no anchor)", address(site))});
            continue;
        }
        const auto& p = *site.anchor;
        const auto& place = p.oldFile.path.empty() ? p.file : p.oldFile;
        const int line = p.oldLine > 0 ? p.oldLine : p.line;
        view.rows.push_back({FoldRowKind::overlayFooter, std::format("      ~ {} {} {} line {}", address(site),
            singleLine(place.path), singleLine(place.revision), line)});
    }
}

}  // namespace

void placeFoldOverlays(std::vector<FoldFileView>& files, const FoldSpec& spec)
{
    using Pin = std::pair<std::string_view, std::string_view>;
    std::map<Pin, std::size_t> pins;
    std::map<std::string_view, std::size_t> paths;
    std::optional<std::size_t> first;
    std::vector<FileSites> sites(files.size());
    for (std::size_t i = 0; i < files.size(); ++i) {
        const auto& file = files[i];
        if (file.presence != Presence::present) continue;
        if (!first) first = i;
        pins.try_emplace({file.file.path, file.file.revision}, i);
        paths.try_emplace(file.file.path, i);
        sites[i].lastLine = lastSourceLine(file.view);
    }
    if (!first) return;

    for (std::size_t order = 0; order < spec.overlays.size(); ++order) {
        const auto& layer = spec.overlays[order];
        for (const auto& record : layer.items) {
            if (record.anchors.empty()) sites[*first].stale.push_back({&record, nullptr, order, layer.prefix});
            for (const auto& anchor : record.anchors) {
                const Site site{&record, &anchor, order, layer.prefix};
                const auto pin = pins.find({anchor.file.path, anchor.file.revision});
                if (pin != pins.end() && anchor.placement != FoldPlacement::stale &&
                    anchor.line > 0 && std::max(anchor.line, anchor.endLine) <= sites[pin->second].lastLine) {
                    sites[pin->second].visible.push_back(site);
                    continue;
                }
                const auto at = paths.find(anchor.file.path.empty() ? anchor.oldFile.path : anchor.file.path);
                sites[at == paths.end() ? *first : at->second].stale.push_back(site);
            }
        }
    }
    std::set<const FoldOverlayItem*> shown;
    for (std::size_t i = 0; i < files.size(); ++i)
        insertRows(files[i].view, sites[i], spec.overlaysPerLine, shown);
}

}  // namespace sub0canvas::detail
