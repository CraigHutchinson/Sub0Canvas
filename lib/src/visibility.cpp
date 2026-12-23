#include "sub0canvas/visibility.hpp"

#include "json_util.hpp"

#include <array>

namespace sub0canvas {

bool visibleStoreEvent(const Store& store, const Event& event, std::span<const std::string> prefixes, const Query::NameSet& named)
{
    if (prefixes.empty()) return true;
    if (event.kind == kActivityTouch) {
        const auto touch = readActivityTouch(event);
        return touch && visibleActivity(store, prefixes, event, *touch);
    }
    const auto hiddenItem = [&](std::string_view key) { return hiddenStoreItem(store, prefixes, key, named); };
    if (hiddenItem(event.subject)) return false;

    const bool tag = event.kind == "item.tag@1" || event.kind == "item.untag@1";
    const bool link = event.kind == "item.link@1" || event.kind == "item.link@2" || event.kind == "item.unlink@1";
    if (!tag && !link) return true;

    // These core envelopes can name a hidden tag or item beyond their subject.
    bool found = false, hidden = false;
    try {
        json::withObject(event.payload, [&](simdjson::ondemand::object& obj) {
            for (auto field : obj) {
                if (json::keyOf(field) != (tag ? "tag" : "key")) continue;
                const std::string_view value = field.value().get_string();
                found = true;
                hidden |= tag ? hiddenByTags(std::array{value}, prefixes, named) : hiddenItem(value);
            }
        });
    } catch (const simdjson::simdjson_error&) {
        return false;
    }
    return found && !hidden;
}

}  // namespace sub0canvas
