#pragma once

#include "sub0canvas/activity.hpp"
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

[[nodiscard]] inline bool visibleActivity(const Store& store, std::span<const std::string> hiddenPrefixes,
                                          const Event& event, const ActivityTouch& touch)
{
    if (hiddenPrefixes.empty()) return true;
    if (hiddenStoreItem(store, hiddenPrefixes, event.subject) || hiddenStoreItem(store, hiddenPrefixes, touch.because)) return false;
    return std::ranges::none_of(touch.targets, [&](const ActivityTarget& target) { return hiddenStoreItem(store, hiddenPrefixes, target.item); });
}

/// Whether `event` may be delivered under `hiddenPrefixes`, judged by what `store` holds now: its subject and whatever else its payload names
/// (query.cpp).
[[nodiscard]] bool visibleStoreEvent(const Store& store, const Event& event, std::span<const std::string> hiddenPrefixes);

}  // namespace sub0canvas
