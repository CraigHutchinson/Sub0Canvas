// The snapshot writer: `layered-doc-1` (docs/LAYERED_DOCUMENT.md), through the one projection (projection.hpp).
#include "sub0canvas/doc_layers.hpp"

#include "projection.hpp"
#include "sub0canvas/content_id.hpp"
#include "sub0canvas/store.hpp"

#include <algorithm>

namespace sub0canvas {

const LayerMeta& issuesLayerMeta()
{
    static const LayerMeta issues{"Issues", "Compiler errors and failing tests from a gate's verdict, each bound to the blocks it names.", "sub0canvas parseIssues"};
    return issues;
}

std::string revisionFileName(const std::string& path, int revision)
{
    std::string name;
    name.reserve(path.size() + 16);
    for (const char c : path) {
        if (c == '%') name += "%25";
        else if (c == '/') name += "%2F";
        else name += c;
    }
    return name + ".r" + std::to_string(revision);
}

std::string layeredJson(const SnapshotSpec& spec, const BlockIndex& index)
{
    // The buffer is sized up front (a snapshot is mostly the texts and the blocks): growing by doubling copies the megabyte-sized document several times.
    std::size_t hint = 4096 + index.jsonSizeHint(spec.eventsFrom);
    for (const auto& [path, text] : spec.files) hint += path.size() + 160 + (spec.textsCarried ? 0 : text.size() + text.size() / 16);
    json::Writer w{hint};
    w.beginObject().kv("schema", "layered-doc-1").kv("turn", spec.turn).key("files").beginObject();
    std::map<std::string, std::string> ids;   // path -> content id
    for (const auto& [path, text] : spec.files) {
        const auto known = spec.textIds.find(path);
        ids[path] = known != spec.textIds.end() ? known->second : contentId(text);
        const int rev = spec.revisions.count(path) ? spec.revisions.at(path) : 0;
        const auto opaque = spec.revisionIds.find(path);
        w.key(path).beginObject();
        projection::writeFileRef(w, rev, opaque != spec.revisionIds.end() ? opaque->second : "r" + std::to_string(rev), ids[path]);
        w.endObject();
    }
    w.endObject();
    {   // each text once: those an earlier snapshot of the document carried are not repeated
        w.key("texts").beginObject();
        // The distinct ids not carried yet, sorted: a text is written at its first file, and the dedupe costs three allocations, not one per text.
        std::vector<std::string_view> fresh;
        fresh.reserve(spec.files.size());
        for (const auto& [path, text] : spec.files) {
            const std::string& id = ids[path];
            if (!spec.textsCarried || !spec.textsCarried->contains(id)) fresh.push_back(id);
        }
        std::ranges::sort(fresh);
        const auto [dupBegin, dupEnd] = std::ranges::unique(fresh);
        fresh.erase(dupBegin, dupEnd);
        std::vector<bool> written(fresh.size(), false);
        for (const auto& [path, text] : spec.files) {
            const std::string& id = ids[path];
            const auto at = std::ranges::lower_bound(fresh, std::string_view{id});
            if (at == fresh.end() || *at != id) continue;   // carried by an earlier snapshot
            const auto slot = written.begin() + (at - fresh.begin());
            if (*slot) continue;
            *slot = true;
            w.kv(id, text);
        }
        w.endObject();
        if (spec.textsCarried) for (const std::string_view id : fresh) spec.textsCarried->emplace(id);
    }
    // The index's own JSON holds blocks, retired and events: spliced in whole, so there is one writer of that shape.
    index.writeJsonMembers(w, spec.eventsFrom, &spec.blockHunks, spec.turn);
    if (spec.hunkCounts) w.key("diffHunks").beginObject().kv("total", static_cast<std::int64_t>(spec.hunkCounts->first)).kv("outside", static_cast<std::int64_t>(spec.hunkCounts->second)).endObject();
    if (!spec.policies.empty()) {
        w.key("policies").beginObject();
        for (const auto& [role, id] : spec.policies) w.kv(role, id);
        w.endObject();
    }
    std::map<std::string, LayerMeta> meta;
    for (const auto& [name, items] : spec.layers) {
        if (const auto given = spec.layerMeta.find(name); given != spec.layerMeta.end()) meta[name] = given->second;
    }
    if (!meta.empty()) {
        w.key("layerMeta").beginObject();
        for (const auto& [name, m] : meta) w.key(name).beginObject().kv("label", m.label).kv("description", m.description).kv("producer", m.producer).endObject();
        w.endObject();
    }
    w.key("layers").beginObject();
    for (const auto& [name, items] : spec.layers) {
        w.key(name).beginArray();
        for (const auto& it : items) {
            w.beginObject();
            projection::writeLayerItemMembers(w, it, it.number);
            w.endObject();
        }
        w.endArray();
    }
    w.endObject();
    // The store's own view of the layers (state, tags, links, authorship), beside the flat items: only when asked for, so a document written without it is byte for byte what it was.
    if (spec.store != nullptr) w.kvRaw("store", spec.store->snapshotJson(spec.storeQuery != nullptr ? *spec.storeQuery : Query{}));
    w.endObject();
    return std::string{w.view()};
}

namespace projection {

void writeFileRef(json::Writer& w, int revision, std::string_view revisionId, std::string_view textId)
{
    w.kv("revision", revision).kv("revisionId", revisionId).kv("textId", textId);
}

}  // namespace projection

}  // namespace sub0canvas
