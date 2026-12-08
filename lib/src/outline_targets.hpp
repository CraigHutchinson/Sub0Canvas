#pragma once

#include "sub0canvas/blocks.hpp"

#include "scan.hpp"

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>
#include <vector>

namespace sub0canvas::detail {

/// How a language writes the boilerplate at the top of a file: its comments and its import or include statements.
struct LeadingSyntax
{
    std::string_view lineComment;                 ///< the line-comment opener
    bool blockComments;                           ///< whether `/*` ... `*/` comments exist
    std::array<std::string_view, 2> imports;      ///< prefixes of an import or include line; an empty one matches nothing
    std::string_view importsName;                 ///< the target name of an import run
    std::string_view regionMarker;                ///< a region marker written after the line-comment opener and a space, empty when no form needs it
    bool groupedImports = false;                  ///< whether an import line that ends with `(` runs to its `)`
};

inline constexpr LeadingSyntax kPythonLeading{"#", false, {"import ", "from "}, "#imports", "# region"};
inline constexpr LeadingSyntax kCFamilyLeading{"//", true, {"#include", {}}, "#includes", ""};

/// Recognize only the leading license/comment and include/import runs; markers and shebangs are separate source.
inline void leadingTargets(std::vector<OutlineNode>& targets, const std::vector<std::string_view>& lines, const LeadingSyntax& syntax, std::size_t start = 0)
{
    bool inComment = false, inGroup = false;
    for (std::size_t i = start; i < lines.size(); ++i) {
        const auto raw = lines[i];
        const auto first = raw.find_first_not_of(" \t\r");
        const auto line = first == raw.npos ? std::string_view{} : raw.substr(first, raw.find_last_not_of(" \t\r") - first + 1);
        if ((line.empty() && !inGroup) || (i == 0 && line.starts_with("#!"))) continue;
        if (line.contains("#region") || line.contains("#endregion") || (!syntax.regionMarker.empty() && line.starts_with(syntax.regionMarker))) break;
        std::string_view name;
        if (inGroup) {
            name = syntax.importsName;
            inGroup = !line.starts_with(')');
        } else if (std::ranges::any_of(syntax.imports, [&](std::string_view prefix) { return !prefix.empty() && line.starts_with(prefix); })) {
            name = syntax.importsName;
            inGroup = syntax.groupedImports && line.ends_with('(');
        } else if (inComment || line.starts_with(syntax.lineComment) || (syntax.blockComments && line.starts_with("/*"))) {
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
            targets.push_back({"boilerplate", std::string(name), std::string(name), number, number, number, 0, 0, scan::signatureOf(line), {}});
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

/// Blocks are whole lines. Of two written so that the second starts on a line of the first and ends after it, only the first is a block: nesting one in
/// the other would let an edit of the second remove the first. `blocks` are in source order, a holder before what it holds.
inline void keepFirstOfSharedLines(std::vector<OutlineNode>& blocks)
{
    std::vector<int> open;   // the last lines of the blocks that still reach the one being read
    std::erase_if(blocks, [&](const OutlineNode& block) {
        while (!open.empty() && open.back() < block.first) open.pop_back();
        if (!open.empty() && block.last > open.back()) return true;
        open.push_back(block.last);
        return false;
    });
}

/// Drop each target that shares lines with a block where neither holds the other: damage, or two things on one line, can leave such a pair, and the
/// merge would then lose the block. `blocks` are flat and in source order. A view must never change which blocks exist.
inline void keepBlocksWhole(std::vector<OutlineNode>& targets, const std::vector<OutlineNode>& blocks)
{
    std::vector<std::pair<int, int>> byLast;
    byLast.reserve(blocks.size());
    for (const auto& block : blocks) byLast.emplace_back(block.last, block.first);
    std::ranges::sort(byLast);
    std::erase_if(targets, [&](const OutlineNode& target) {
        for (auto it = std::ranges::upper_bound(blocks, target.first, {}, &OutlineNode::first); it != blocks.end() && it->first <= target.last; ++it)
            if (it->last > target.last) return true;
        for (auto it = std::ranges::lower_bound(byLast, std::pair{target.first, 0}); it != byLast.end() && it->first < target.last; ++it)
            if (it->second < target.first) return true;
        return false;
    });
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
