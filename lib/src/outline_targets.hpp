#pragma once

#include "sub0canvas/blocks.hpp"

#include "scan.hpp"

#include <algorithm>

namespace sub0canvas::detail {

/// Recognize only the leading license/comment and include/import runs; markers and shebangs are separate source.
inline void leadingTargets(std::vector<OutlineNode>& targets, const std::vector<std::string_view>& lines, bool python, std::size_t start = 0)
{
    bool inComment = false;
    for (std::size_t i = start; i < lines.size(); ++i) {
        const auto raw = lines[i];
        const auto first = raw.find_first_not_of(" \t\r");
        const auto line = first == raw.npos ? std::string_view{} : raw.substr(first, raw.find_last_not_of(" \t\r") - first + 1);
        if (line.empty() || (i == 0 && line.starts_with("#!"))) continue;
        if (line.contains("#region") || line.contains("#endregion") || (python && line.starts_with("# region"))) break;
        std::string_view name;
        if (python ? (line.starts_with("import ") || line.starts_with("from ")) : line.starts_with("#include")) {
            name = python ? "#imports" : "#includes";
        } else if (inComment || (python ? line.starts_with('#') : (line.starts_with("//") || line.starts_with("/*")))) {
            name = "#header";
            if (line.starts_with("/*")) inComment = true;
            if (line.contains("*/")) inComment = false;
        } else {
            break;
        }
        const int number = static_cast<int>(i) + 1;
        if (!targets.empty() && targets.back().name == name && targets.back().last + 1 == number)
            targets.back().last = number;
        else
            targets.push_back({"boilerplate", std::string(name), std::string(name), number, number, number, 0, 0, scan::collapse(line), {}});
    }
}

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
inline bool mergeOutlineTargets(Outline& outline, std::vector<OutlineNode> targets)
{
    bool crossing = false;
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
                if (node.last > parent.last) crossing = true;
                continue;
            }
        }
        auto& siblings = ancestors.empty() ? outline.nodes : ancestors.back()->children;
        siblings.push_back(std::move(node));
        ancestors.push_back(&siblings.back());
    }
    return crossing;
}

}  // namespace sub0canvas::detail
