#pragma once
/// @file visibility.hpp
/// What a reader may be shown (docs/QUERY.md): an item carrying a tag with a hidden prefix, and every event that would name it. One account, for the query,
/// the snapshot and whatever else hands a store's contents to a reader.

#include "sub0canvas/activity.hpp"
#include "sub0canvas/store.hpp"

#include <algorithm>
#include <span>
#include <string>
#include <string_view>

namespace sub0canvas {

/// Whether `tag` starts with one of `prefixes`.
[[nodiscard]] inline bool hasHiddenTagPrefix(std::string_view tag, std::span<const std::string> prefixes)
{
    return std::ranges::any_of(prefixes, [&](const auto& prefix) { return tag.starts_with(prefix); });
}

/// Whether something carrying `tags` is hidden: one of them has a hidden prefix and the reader did not ask for it by name (`named`, R-BB-10).
template <class Tags, class Named = Query::NameSet>
[[nodiscard]] bool hiddenByTags(const Tags& tags, std::span<const std::string> prefixes, const Named& named = {})
{
    return std::ranges::any_of(tags, [&](const auto& tag) { return hasHiddenTagPrefix(tag, prefixes) && std::ranges::find(named, tag) == std::ranges::end(named); });
}

/// Whether an event of `kind` may name an item or tag beyond its subject (a tag, a link, an activity touch): for any other, a reader that has judged the
/// subject has judged the event.
[[nodiscard]] bool namesBeyondSubject(std::string_view kind);

/// Whether the item `key` of `store` is hidden; an unknown or empty key is not.
[[nodiscard]] inline bool hiddenStoreItem(const Store& store, std::span<const std::string> prefixes, std::string_view key, const Query::NameSet& named = {})
{
    if (key.empty() || prefixes.empty()) return false;
    const StoredItem* item = store.item(key);
    return item && hiddenByTags(item->tags, prefixes, named);
}

/// Whether an activity touch may be delivered: neither its subject, its reason nor any target is hidden.
[[nodiscard]] inline bool visibleActivity(const Store& store, std::span<const std::string> hiddenPrefixes,
                                          const Event& event, const ActivityTouch& touch)
{
    if (hiddenPrefixes.empty()) return true;
    if (hiddenStoreItem(store, hiddenPrefixes, event.subject) || hiddenStoreItem(store, hiddenPrefixes, touch.because)) return false;
    return std::ranges::none_of(touch.targets, [&](const ActivityTarget& target) { return hiddenStoreItem(store, hiddenPrefixes, target.item); });
}

/// Whether `event` may be delivered under `hiddenPrefixes`, judged by what `store` holds now: its subject and whatever else its payload names. A tag in `named`
/// was asked for by name and does not hide.
[[nodiscard]] bool visibleStoreEvent(const Store& store, const Event& event, std::span<const std::string> hiddenPrefixes, const Query::NameSet& named = {});

}  // namespace sub0canvas
