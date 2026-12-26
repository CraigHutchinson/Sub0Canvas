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
    bool script = false;                          ///< JavaScript's forms: `import {` over lines, `require(` and `'use strict'`
};

inline constexpr LeadingSyntax kPythonLeading{"#", false, {"import ", "from "}, "#imports", "# region", true};
inline constexpr LeadingSyntax kCFamilyLeading{"//", true, {"#include", {}}, "#includes", ""};

/// Recognize only the leading license/comment and include/import runs; markers and shebangs are separate source.
inline void leadingTargets(std::vector<OutlineNode>& targets, const std::vector<std::string_view>& lines, const LeadingSyntax& syntax, std::size_t start = 0)
{
    bool inComment = false, inGroup = false, continued = false;
    int depth = 0;   // brackets an import statement has opened and not closed (Python, Go)
    const bool preprocessed = syntax.imports[0] == "#include";
    const bool script = syntax.script;
    const std::size_t before = targets.size();
    std::size_t includes = 0;   // one past the C include run, which later includes and their conditions extend
    bool adjoinsCode = false;
    for (std::size_t i = start; i < lines.size(); ++i) {
        const auto raw = lines[i];
        const auto line = scan::trim(raw, " \t\r");
        if (line.empty() && !inGroup) { adjoinsCode = false; continue; }
        if (i == 0 && line.starts_with("#!")) continue;
        if (line.contains("#region") || line.contains("#endregion") || (!syntax.regionMarker.empty() && line.starts_with(syntax.regionMarker))) break;
        const int number = static_cast<int>(i) + 1;
        const bool imports = std::ranges::any_of(syntax.imports, [&](std::string_view prefix) { return !prefix.empty() && line.starts_with(prefix); }) ||
                             (script && (line.starts_with("'use strict'") || line.starts_with("\"use strict\"") ||
                                         ((line.starts_with("const ") || line.starts_with("let ") || line.starts_with("var ")) && line.contains("require("))));
        if (includes != 0 && (continued || (line.starts_with('#') && !imports))) {   // a condition or define among the includes belongs to them
            targets[includes - 1].last = number;
            continued = line.ends_with('\\');
            continue;
        }
        std::string_view name;
        // Whether a bracketed import goes on after this line: a wrapped import is one statement, wherever its lines break.
        const auto goesOn = [&] {
            const auto code = line.substr(0, line.find(syntax.lineComment));
            depth += static_cast<int>(std::ranges::count(code, '(') - std::ranges::count(code, ')'));
            return depth > 0 || code.ends_with('\\');
        };
        if (inGroup) {
            name = syntax.importsName;
            inGroup = script ? !line.contains('}') : goesOn();
        } else if (imports) {
            name = syntax.importsName;
            depth = 0;
            inGroup = (syntax.groupedImports && goesOn()) || (script && line.contains('{') && !line.contains('}'));
            if (includes != 0) {
                targets[includes - 1].last = number;
                continue;
            }
        } else if (inComment || line.starts_with(syntax.lineComment) || (syntax.blockComments && line.starts_with("/*"))) {
            name = "#header";
            if (line.starts_with("/*")) inComment = true;
            if (line.contains("*/")) inComment = false;
            if (includes != 0) continue;   // a comment between includes does not end them
        } else {
            // A comment directly above the first definition is that definition's, not the file's header.
            if (adjoinsCode && targets.size() > before && targets.back().name == "#header") targets.pop_back();
            break;
        }
        adjoinsCode = name == "#header";
        if (!targets.empty() && targets.back().name == name && targets.back().last + 1 == number)
            targets.back().last = number;
        else
            targets.push_back({"boilerplate", std::string(name), std::string(name), number, number, number, 0, 0, scan::signatureOf(line), {}});
        if (preprocessed && name == syntax.importsName) includes = targets.size();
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
                else {
                    auto& holder = *ancestors.back();
                    holder.members.push_back({std::move(node.kind), std::move(node.qualifiedName)});
                    for (auto& member : node.members) holder.members.push_back(std::move(member));
                }
                continue;
            }
        }
        auto& siblings = ancestors.empty() ? outline.nodes : ancestors.back()->children;
        siblings.push_back(std::move(node));
        ancestors.push_back(&siblings.back());
    }
    return crossing;
}

/// Standard outline ordering: ascending `first`, descending `last` (enclosing spans before inner ones).
inline bool outlineNodeOrder(const OutlineNode& a, const OutlineNode& b)
{
    return a.first != b.first ? a.first < b.first : a.last > b.last;
}

/// Deduplicates shared lines, sorts blocks and targets, keeps blocks whole, and merges targets into `out`.
inline void finalizeOutline(Outline& out, std::vector<OutlineNode> extras)
{
    keepFirstOfSharedLines(out.nodes);
    std::ranges::stable_sort(out.nodes, outlineNodeOrder);
    std::ranges::stable_sort(extras, outlineNodeOrder);
    keepBlocksWhole(extras, out.nodes);
    if (mergeOutlineTargets(out, std::move(extras))) out.partial = true;
}

/// Extracts `region`'s bytes and source-line (and optional column) mapping in a single forward pass.
/// Returns false and leaves cursor state untouched when any range is out of order, empty-invalid, or out of bounds.
inline bool extractEmbeddedRegion(const EmbeddedRegion& region, std::string_view text, std::size_t& counted, int& line, std::size_t& lineStart,
                                  std::string& body, std::vector<int>& lineOf, std::vector<int>* columnOf = nullptr)
{
    body.clear();
    lineOf.clear();
    if (columnOf) columnOf->clear();
    if (region.ranges.empty()) return false;
    std::size_t at = counted;
    int atLine = line;
    std::size_t atLineStart = lineStart;
    bool opensLine = true;
    for (const auto& range : region.ranges) {
        if (range.from < at || range.to < range.from || range.to > text.size()) return false;
        const std::string_view gap = text.substr(at, range.from - at);
        atLine += static_cast<int>(scan::countNewlines(gap));
        if (const auto nl = gap.rfind('\n'); nl != std::string_view::npos) atLineStart = at + nl + 1;
        std::size_t column = range.from - atLineStart;
        for (const char c : text.substr(range.from, range.to - range.from)) {
            if (opensLine) {
                lineOf.push_back(atLine);
                if (columnOf) columnOf->push_back(static_cast<int>(column));
            }
            if (c == '\n') {
                ++atLine;
                column = 0;
                opensLine = true;
            } else {
                ++column;
                opensLine = false;
            }
            body += c;
        }
        if (const auto nl = text.substr(range.from, range.to - range.from).rfind('\n'); nl != std::string_view::npos)
            atLineStart = range.from + nl + 1;
        at = range.to;
    }
    if (body.empty()) return false;
    counted = at;
    line = atLine;
    lineStart = atLineStart;
    return true;
}

}  // namespace sub0canvas::detail
