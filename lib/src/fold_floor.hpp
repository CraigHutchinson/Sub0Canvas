#pragma once
#include "sub0canvas/outline.hpp"

#include <functional>
#include <string>
#include <vector>

namespace sub0canvas::detail {

/// `spec` with the requests that bring a view of `paths` up to its floor, by raising whole files a level at a time without passing the workspace budget.
/// `cost` renders a view of a spec and gives its bytes.
[[nodiscard]] FoldSpec raisedToFloor(const FoldSpec& spec, std::vector<std::string> paths, const std::function<std::size_t(const FoldSpec&)>& cost);

}  // namespace sub0canvas::detail
