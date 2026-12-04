#pragma once

#include "sub0canvas/blocks.hpp"
#include "sub0canvas/outline.hpp"

namespace sub0canvas::detail {

struct OrderedFoldRequest { const FoldRequest* request; std::size_t order; };

/// Plan one file's view from its source text and marker-nested outline.
[[nodiscard]] FoldView planFoldFile(const FileRef& file, const std::string& text, const FoldSpec& spec, Outline outline, FoldStructure* structure = nullptr,
                                   std::vector<FoldBudgetDemand>* demands = nullptr, FoldBudgetAudit* audit = nullptr,
                                   std::span<const OrderedFoldRequest> requests = {});

/// The same byte accounting as the public renderer, for incremental budget choices.
[[nodiscard]] std::size_t foldRowCost(const FoldView& view, const FoldRow& row, FoldTextOptions options);
[[nodiscard]] std::size_t foldRecordCost(const FoldRecord& record, FoldTextOptions options);

}  // namespace sub0canvas::detail
