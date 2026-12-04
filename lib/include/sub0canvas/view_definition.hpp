#pragma once

#include "sub0canvas/outline.hpp"

#include <compare>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas {

/// A file in a pinned mount. Line addresses are local to this exact binding.
struct ViewFileKey
{
    std::string mount, revision, path;
    auto operator<=>(const ViewFileKey&) const = default;
};

/// Inclusive source coverage and its requested fold detail.
struct ViewSpan
{
    ViewFileKey file;
    int first, last;
    FoldLevel level;
    bool operator==(const ViewSpan&) const = default;
};

enum class ViewSetOp { unite, intersect, subtract, difference, overlay };

struct ViewStackLayer
{
    std::vector<ViewSpan> selection, exclude;
};

struct ViewSpanChange
{
    ViewFileKey file;
    int first, last;
    std::optional<FoldLevel> before, after;
    bool operator==(const ViewSpanChange&) const = default;
};

/// Combine two canonical, sorted sets of nonoverlapping spans at a common pin.
[[nodiscard]] std::vector<ViewSpan> combineViewSpans(const std::vector<ViewSpan>& left, const std::vector<ViewSpan>& right, ViewSetOp op);

/// Apply bottom-to-top layers with the highest directive winning at each source interval.
[[nodiscard]] std::vector<ViewSpan> stackViewSpans(const std::vector<ViewStackLayer>& layers);

/// Compare canonical spans. Missing detail on one side denotes an addition or removal.
[[nodiscard]] std::vector<ViewSpanChange> compareViewSpans(const std::vector<ViewSpan>& before, const std::vector<ViewSpan>& after);

/// Evaluate portable selectors against provider-supplied, authorized source bindings.
[[nodiscard]] std::expected<std::string, std::string> evaluateViewJson(std::string_view request);

}  // namespace sub0canvas
