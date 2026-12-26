#include "sub0canvas/layer_cut.hpp"

#include "projection.hpp"
#include "sub0canvas/visibility.hpp"

namespace sub0canvas {

std::expected<std::string, std::string> scopedLayersJson(const Store& owned, const Store& authority, std::span<const std::string> hiddenPrefixes,
                                                         std::size_t maxBytes, const AnchorPlacement& place)
{
    const auto tooLarge = [] { return std::unexpected(std::string("the scoped layer projection exceeds the query response limit")); };
    json::Writer w;
    w.beginObject();
    for (const auto& [name, items] : owned.state().layers) {
        bool started = false;
        int number = 0;
        for (const StoredItem* item : items) {
            ++number;
            if (hiddenStoreItem(owned, hiddenPrefixes, item->item.key) || hiddenStoreItem(authority, hiddenPrefixes, item->item.key)) continue;
            if (!started) w.key(name).beginArray();
            started = true;
            w.beginObject();
            projection::writeStoredLayerItemMembers(w, owned, *item, number, hiddenPrefixes, &authority);
            const auto anchors = owned.sourceAnchors(*item);
            if (!anchors.empty()) {
                w.key("sourcePlacements").beginArray();
                for (const auto& anchor : anchors) {
                    if (const auto placed = place(anchor)) w.raw(*placed);
                    else w.null();
                    if (w.view().size() > maxBytes) return tooLarge();
                }
                w.endArray();
            }
            w.endObject();
            if (w.view().size() > maxBytes) return tooLarge();
        }
        if (started) w.endArray();
    }
    if (w.endObject().view().size() > maxBytes) return tooLarge();
    return w.take();
}

}  // namespace sub0canvas
