#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace sub0canvas {

enum class FoldBudgetOutcome { requested, reduced, minimum };

struct FoldBudgetFit
{
    std::size_t bytes;
    FoldBudgetOutcome outcome;
};

/// A resolved request protects the visible rows in this interval. Later requests rank higher.
struct FoldBudgetDemand
{
    int first, last;
    std::size_t order;
};

struct FoldBudgetReduction
{
    std::string path;
    int first, last;
    std::size_t requestOrder, bytesBefore, bytesAfter;
};

struct FoldBudgetPolicy
{
    std::size_t backgroundRowsPerCandidate = 64; ///< zero keeps each background run intact
};

struct FoldBudgetAudit
{
    std::size_t limit = 0, requestedBytes = 0, finalBytes = 0;
    std::size_t rowsExamined = 0, candidates = 0;
    bool usedMinimum = false;
    std::vector<FoldBudgetReduction> reductions;
};

/// Try candidates in policy order until one fits. The caller stages each next candidate and
/// returns its total cost. An exhausted policy leaves the last (minimum) candidate staged.
/// Costs can be measured from complete rows or maintained incrementally over multiple scopes.
template<class NextCost>
[[nodiscard]] FoldBudgetFit fitFoldBudget(std::size_t limit, std::size_t requested, NextCost nextCost)
{
    if (requested <= limit) return {requested, FoldBudgetOutcome::requested};
    auto bytes = requested;
    while (const std::optional<std::size_t> next = nextCost()) {
        bytes = *next;
        if (bytes <= limit) return {bytes, FoldBudgetOutcome::reduced};
    }
    return {bytes, FoldBudgetOutcome::minimum};
}

}  // namespace sub0canvas
