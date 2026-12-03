#pragma once

#include "sub0canvas/blocks.hpp"

#include <algorithm>

namespace sub0canvas::detail {

inline void flattenOutline(std::vector<OutlineNode> nested, std::vector<OutlineNode>& flat)
{
    for (auto& node : nested) {
        auto children = std::move(node.children);
        node.children.clear();
        flat.push_back(std::move(node));
        if (!children.empty()) flattenOutline(std::move(children), flat);
    }
}

/// Merge the base blocks with the additional fold targets in source order, preserving the block spans and names.
inline void mergeOutlineTargets(Outline& outline, std::vector<OutlineNode> targets)
{
    auto blocks = std::move(outline.nodes);
    if (std::ranges::any_of(blocks, [](const auto& n) { return !n.children.empty(); })) {
        std::vector<OutlineNode> flat;
        flattenOutline(std::move(blocks), flat);
        blocks = std::move(flat);
    }
    outline.nodes.clear();
    std::vector<OutlineNode*> ancestors;
    std::size_t block = 0, target = 0;
    while (block < blocks.size() || target < targets.size()) {
        const bool takeTarget = target < targets.size() &&
            (block == blocks.size() || targets[target].first < blocks[block].first ||
             (targets[target].first == blocks[block].first && targets[target].last > blocks[block].last));
        auto node = takeTarget ? std::move(targets[target++]) : std::move(blocks[block++]);
        if (node.last < node.first) continue;  // an incomplete declaration has no closed span
        while (!ancestors.empty() && node.first > ancestors.back()->last) ancestors.pop_back();
        if (!ancestors.empty()) {
            const auto& parent = *ancestors.back();
            if (node.last > parent.last || (node.first == parent.first && node.last == parent.last)) {
                if (node.last > parent.last) outline.partial = true;
                continue;
            }
        }
        auto& siblings = ancestors.empty() ? outline.nodes : ancestors.back()->children;
        siblings.push_back(std::move(node));
        ancestors.push_back(&siblings.back());
    }
}

}  // namespace sub0canvas::detail
