#pragma once

#include "sub0canvas/store.hpp"

#include <algorithm>
#include <span>
#include <string>
#include <string_view>

namespace sub0canvas {

[[nodiscard]] inline bool hasHiddenTagPrefix(std::string_view tag, std::span<const std::string> prefixes)
{
    return std::ranges::any_of(prefixes, [&](const auto& prefix) { return tag.starts_with(prefix); });
}

[[nodiscard]] inline bool hiddenStoreItem(const Store& store, std::span<const std::string> prefixes, std::string_view key)
{
    if (key.empty() || prefixes.empty()) return false;
    const StoredItem* item = store.item(key);
    return item && std::ranges::any_of(item->tags, [&](const auto& tag) { return hasHiddenTagPrefix(tag, prefixes); });
}

}  // namespace sub0canvas
