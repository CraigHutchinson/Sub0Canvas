#include "sub0canvas/visibility.hpp"

#include "json_util.hpp"

#include <array>

namespace sub0canvas {

namespace {
bool isTagKind(std::string_view kind) { return kind == "item.tag@1" || kind == "item.untag@1"; }
bool isLinkKind(std::string_view kind) { return kind == "item.link@1" || kind == "item.link@2" || kind == "item.unlink@1"; }
}  // namespace

bool namesBeyondSubject(std::string_view kind) { return isTagKind(kind) || isLinkKind(kind) || kind == kActivityTouch; }

bool visibleStoreEvent(const Store& store, const Event& event, std::span<const std::string> prefixes, const Query::NameSet& named)
{
    if (prefixes.empty()) return true;
    if (event.kind == kActivityTouch) {
        const auto touch = readActivityTouch(event);
        return touch && visibleActivity(store, prefixes, event, *touch);
    }
    const auto hiddenItem = [&](std::string_view key) { return hiddenStoreItem(store, prefixes, key, named); };
    if (hiddenItem(event.subject)) return false;

    const bool tag = isTagKind(event.kind);
    if (!tag && !isLinkKind(event.kind)) return true;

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
