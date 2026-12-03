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

FoldAnnotation showSite(const Site& site, bool first)
{
    const auto& anchor = *site.anchor;
    const auto& item = site.record->item;
    FoldAnnotation annotation{address(site), item.kind, item.title};
    annotation.line = anchor.line;
    annotation.column = anchor.column;
    annotation.endLine = anchor.endLine;
    annotation.moved = anchor.placement == FoldPlacement::moved;
    annotation.repeated = !first;
    if (annotation.moved) {
        annotation.reference = anchor.oldFile;
        if (annotation.reference->path == anchor.file.path) annotation.reference->path.clear();
        annotation.oldLine = anchor.oldLine;
    }
    return annotation;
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
                    view.rows.push_back({FoldRowKind::overlay, {}, 0, 0, 0, showSite(*next, shown.insert(next->record).second)});
                ++count;
                ++next;
            }
            if (count > perLine)
                view.rows.push_back({FoldRowKind::overlay, {}, 0, static_cast<int>(count - perLine)});
        }
    }
    for (const auto& site : sites.stale) {
        FoldAnnotation annotation{address(site), {}, {}};
        if (site.anchor != nullptr) {
            const auto& anchor = *site.anchor;
            annotation.reference = anchor.oldFile.path.empty() ? anchor.file : anchor.oldFile;
            annotation.line = anchor.oldLine > 0 ? anchor.oldLine : anchor.line;
        }
        view.rows.push_back({FoldRowKind::overlayFooter, {}, 0, 0, 0, std::move(annotation)});
    }
}

}  // namespace

void placeFoldOverlays(std::vector<FoldFileView>& files, const FoldSpec& spec)
{
    using Pin = std::pair<std::string_view, std::string_view>;
    std::map<Pin, std::size_t> pins;
    std::map<std::string_view, std::size_t> paths;
    std::vector<FileSites> sites(files.size());
    for (std::size_t i = 0; i < files.size(); ++i) {
        const auto& file = files[i];
        if (file.presence != Presence::present) continue;
        pins.try_emplace({file.file.path, file.file.revision}, i);
        paths.try_emplace(file.file.path, i);
        sites[i].lastLine = lastSourceLine(file.view);
    }
    FileSites unplaced;

    for (std::size_t order = 0; order < spec.overlays.size(); ++order) {
        const auto& layer = spec.overlays[order];
        for (const auto& record : layer.items) {
            if (record.anchors.empty()) unplaced.stale.push_back({&record, nullptr, order, layer.prefix});
            for (const auto& anchor : record.anchors) {
                const Site site{&record, &anchor, order, layer.prefix};
                const auto pin = pins.find({anchor.file.path, anchor.file.revision});
                if (pin != pins.end() && anchor.placement != FoldPlacement::stale &&
                    anchor.line > 0 && std::max(anchor.line, anchor.endLine) <= sites[pin->second].lastLine) {
                    sites[pin->second].visible.push_back(site);
                    continue;
                }
                const auto at = paths.find(anchor.file.path.empty() ? anchor.oldFile.path : anchor.file.path);
                (at == paths.end() ? unplaced : sites[at->second]).stale.push_back(site);
            }
        }
    }
    std::set<const FoldOverlayItem*> shown;
    for (std::size_t i = 0; i < files.size(); ++i)
        insertRows(files[i].view, sites[i], spec.overlaysPerLine, shown);
    if (!unplaced.stale.empty()) {
        FoldFileView summary;
        summary.view.rows.push_back({FoldRowKind::notice, "(overlays not placed in the view)"});
        insertRows(summary.view, unplaced, spec.overlaysPerLine, shown);
        files.push_back(std::move(summary));
    }
}

}  // namespace sub0canvas::detail
