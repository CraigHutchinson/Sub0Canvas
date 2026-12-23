#include "fold_plan.hpp"

#include <algorithm>
#include <iterator>
#include <map>
#include <queue>
#include <tuple>
#include <utility>

namespace sub0canvas {
namespace {

struct Span
{
    std::size_t begin, end, bytes;
    int first, last;
    std::size_t order;
};

struct Cut
{
    Span span;
    std::size_t markerBytes;
};

struct FileCuts
{
    std::map<std::size_t, Cut> cuts;
    std::vector<Span> minimum;
};

struct Candidate
{
    std::size_t file, saving;
    Span span;
};

FoldRecord marker(const FoldFileView& file, const Span& span)
{
    const auto range = std::to_string(span.first) + "-" + std::to_string(span.last);
    const bool whole = file.structure && span.first == 1 && span.last == file.structure->lines;
    return {file.file.path, file.file.revision, whole ? file.file.path : range,
            whole ? "file " + file.file.path : "budget", span.first, span.last, FoldLevel::line};
}

bool content(const FoldRow& row)
{
    return row.kind == FoldRowKind::source || row.kind == FoldRowKind::fold || row.kind == FoldRowKind::changed;
}

/// Rank contiguous runs of visible rows. Sweep demand starts and expire them from the
/// priority queue as the output advances. Projection gaps always start a new run.
std::size_t indexFile(const FoldFileView& file, std::size_t index, const FoldTextOptions& options, FileCuts& plan,
                      std::vector<Candidate>& candidates, FoldBudgetAudit* audit, FoldBudgetPolicy policy)
{
    auto demands = file.budgetDemands;
    std::ranges::sort(demands, {}, &FoldBudgetDemand::first);
    std::priority_queue<std::pair<std::size_t, int>> active;
    std::size_t next = 0, bytes = 0;
    std::optional<Span> run;
    std::size_t runRows = 0;
    const auto emit = [&] {
        if (!run) return;
        const auto cost = detail::foldRecordCost(marker(file, *run), options);
        candidates.push_back({index, run->bytes > cost ? run->bytes - cost : 0, *run});
    };
    for (std::size_t i = 0; i < file.view.rows.size(); ++i) {
        const auto& row = file.view.rows[i];
        if (!content(row)) continue;
        if (audit) ++audit->rowsExamined;
        const auto first = row.kind == FoldRowKind::fold ? file.view.folds[row.foldIndex].first : row.number;
        const auto last = row.kind == FoldRowKind::fold ? file.view.folds[row.foldIndex].last : row.number;
        const auto rowBytes = detail::foldRowCost(file.view, row, options);
        bytes += rowBytes;
        while (next < demands.size() && demands[next].first <= last) {
            active.emplace(demands[next].order, demands[next].last);
            ++next;
        }
        while (!active.empty() && active.top().second < first) active.pop();
        const auto order = active.empty() ? 0 : active.top().first;
        const Span part{i, i + 1, rowBytes, first, last, order};
        const auto extend = [&](Span& span) {
            span.end = part.end;
            span.last = part.last;
            span.bytes += part.bytes;
            span.order = std::max(span.order, part.order);
        };
        if (plan.minimum.empty() || plan.minimum.back().last + 1 != first) plan.minimum.push_back(part);
        else extend(plan.minimum.back());
        const bool chunkFull = order == 0 && policy.backgroundRowsPerCandidate != 0 && runRows >= policy.backgroundRowsPerCandidate;
        if (run && run->last + 1 == first && run->order == order && !chunkFull) {
            extend(*run);
            ++runRows;
        } else {
            emit();
            run = part;
            runRows = 1;
        }
    }
    emit();
    return bytes;
}

void materialize(FoldFileView& file, const FileCuts& plan)
{
    if (plan.cuts.empty()) return;
    FoldView view;
    auto cut = plan.cuts.begin();
    for (std::size_t i = 0; i < file.view.rows.size(); ++i) {
        if (cut != plan.cuts.end() && i == cut->second.span.begin) {
            const auto span = cut->second.span;
            view.rows.push_back({FoldRowKind::fold, {}, 0, 0, view.folds.size()});
            view.folds.push_back(marker(file, span));
            for (; i + 1 < span.end; ++i)
                if (!content(file.view.rows[i + 1])) view.rows.push_back(std::move(file.view.rows[i + 1]));
            ++cut;
            continue;
        }
        auto row = std::move(file.view.rows[i]);
        if (row.kind == FoldRowKind::fold) {
            view.folds.push_back(std::move(file.view.folds[row.foldIndex]));
            row.foldIndex = view.folds.size() - 1;
        }
        view.rows.push_back(std::move(row));
    }
    if (file.structure) {
        const auto applyCut = [](auto& scope, const Span& cut, int first, int last) {
            const bool whole = cut.first <= first && last <= cut.last;
            if (whole) scope.level = FoldLevel::line;
            auto& result = scope.levelResult;
            if (!result || result->requested <= FoldLevel::line || result->outcome == FoldLevelOutcome::hiddenByAncestor) return;
            // A refusal stays a refusal, but its effective grade must still describe the rows this cut leaves.
            if (result->outcome == FoldLevelOutcome::applied) result->outcome = FoldLevelOutcome::budgetReduced;
            result->effective = whole ? std::optional{FoldLevel::line} : std::nullopt;
        };
        auto it = plan.cuts.begin();
        for (auto& scope : file.structure->scopes) {
            // Outline preorder has nondecreasing starts.
            while (it != plan.cuts.end() && it->second.span.last < scope.first) ++it;
            if (it != plan.cuts.end() && it->second.span.first <= scope.last)
                applyCut(scope, it->second.span, scope.first, scope.last);
        }
        applyCut(*file.structure, plan.cuts.begin()->second.span, 1, file.structure->lines);
    }
    file.view = std::move(view);
}

}  // namespace

FoldBudgetFit budgetFoldViews(std::span<FoldFileView> views, std::size_t limit, const FoldTextOptions& options, FoldBudgetAudit* audit, FoldBudgetPolicy policy)
{
    if (audit) { *audit = {}; audit->limit = limit; }
    std::vector<FileCuts> plans(views.size());
    std::vector<Candidate> candidates;
    std::size_t bytes = 0;
    for (std::size_t file = 0; file < views.size(); ++file)
        bytes += indexFile(views[file], file, options, plans[file], candidates, audit, policy);
    if (audit) { audit->requestedBytes = bytes; audit->candidates = candidates.size(); }
    if (bytes > limit) {
        std::ranges::sort(candidates, [](const Candidate& a, const Candidate& b) {
            if (a.span.order != b.span.order) return a.span.order < b.span.order;
            if (a.saving != b.saving) return a.saving > b.saving;
            return std::tie(a.file, a.span.begin) < std::tie(b.file, b.span.begin);
        });
    }
    const auto record = [&](const FoldFileView& file, const Span& span, std::size_t before, std::size_t after) {
        if (audit) audit->reductions.push_back({file.file.path, span.first, span.last, span.order, before, after});
    };
    auto next = candidates.begin();
    bool minimum = false;
    const auto fit = fitFoldBudget(limit, bytes, [&]() -> std::optional<std::size_t> {
        while (next != candidates.end()) {
            const auto& candidate = *next++;
            auto& cuts = plans[candidate.file].cuts;
            const auto& file = views[candidate.file];
            auto span = candidate.span;
            auto removed = span.bytes;
            const auto right = cuts.lower_bound(span.begin);
            auto first = right, end = right;
            if (right != cuts.begin()) {
                const auto left = std::prev(right);
                if (left->second.span.last + 1 == span.first) {
                    first = left;
                    span.first = left->second.span.first;
                    span.begin = left->second.span.begin;
                    span.bytes += left->second.span.bytes;
                    removed += left->second.markerBytes;
                }
            }
            if (right != cuts.end() && span.last + 1 == right->second.span.first) {
                span.last = right->second.span.last;
                span.end = right->second.span.end;
                span.bytes += right->second.span.bytes;
                removed += right->second.markerBytes;
                ++end;
            }
            const auto cost = detail::foldRecordCost(marker(file, span), options);
            if (cost >= removed) continue;
            cuts.erase(first, end);
            cuts.emplace(span.begin, Cut{span, cost});
            bytes -= removed - cost;
            record(file, span, removed, cost);
            return bytes;
        }
        if (minimum) return std::nullopt;
        minimum = true;
        // Keep one marker per contiguous range, even if a marker costs more than its source.
        bytes = 0;
        for (std::size_t index = 0; index < views.size(); ++index) {
            auto& plan = plans[index];
            auto previous = std::exchange(plan.cuts, {});
            auto cut = previous.begin();
            for (const auto& span : plan.minimum) {
                auto before = span.bytes;
                for (; cut != previous.end() && cut->first < span.end; ++cut)
                    before = before - cut->second.span.bytes + cut->second.markerBytes;
                const auto cost = detail::foldRecordCost(marker(views[index], span), options);
                plan.cuts.emplace(span.begin, Cut{span, cost});
                bytes += cost;
                if (before != cost) record(views[index], span, before, cost);
            }
        }
        return bytes;
    });
    for (std::size_t file = 0; file < views.size(); ++file) materialize(views[file], plans[file]);
    if (audit) { audit->finalBytes = fit.bytes; audit->usedMinimum = minimum; }
    return fit;
}

}  // namespace sub0canvas
