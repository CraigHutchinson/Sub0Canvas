// Layer data as JSON: an item and its anchors (layer_json.hpp).
#include "layer_json.hpp"

namespace sub0canvas::projection {

std::string_view confidenceName(Anchor::Confidence c)
{
    return c == Anchor::Confidence::exact ? "exact" : c == Anchor::Confidence::suspect ? "suspect" : "none";
}

Anchor::Confidence parseConfidence(std::string_view c)
{
    if (c == "exact") return Anchor::Confidence::exact;
    if (c == "suspect") return Anchor::Confidence::suspect;
    return Anchor::Confidence::none;
}

void writeLayerItemMembers(json::Writer& w, const LayerItem& it, int number)
{
    w.kv("id", it.key).kv("number", number).kv("kind", it.kind).kv("title", it.title).kv("detail", it.detail).key("anchors").beginArray();
    for (const auto& a : it.anchors) {
        w.beginObject().kv("blockId", a.blockId).kv("path", a.path).kv("line", a.line);
        if (a.column > 0) w.kv("column", a.column);
        if (a.endColumn > 0) w.kv("endLine", a.endLine).kv("endColumn", a.endColumn);
        w.kv("confidence", confidenceName(a.confidence)).endObject();
    }
    w.endArray();
}

}  // namespace sub0canvas::projection
