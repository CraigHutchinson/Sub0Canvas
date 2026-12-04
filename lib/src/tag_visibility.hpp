#pragma once

#include <algorithm>
#include <span>
#include <string>
#include <string_view>

namespace sub0canvas {

[[nodiscard]] inline bool hasHiddenTagPrefix(std::string_view tag, std::span<const std::string> prefixes)
{
    return std::ranges::any_of(prefixes, [&](const auto& prefix) { return tag.starts_with(prefix); });
}

}  // namespace sub0canvas
