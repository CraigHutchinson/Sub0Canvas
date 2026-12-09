// The snapshot writer: `layered-doc-1` (docs/LAYERED_DOCUMENT.md), through the one projection (projection.hpp).
#include "sub0canvas/doc_layers.hpp"

#include "anchor_json.hpp"
#include "projection.hpp"
#include "sub0canvas/content_id.hpp"
#include "sub0canvas/store.hpp"
#include "sub0canvas/visibility.hpp"

#include <algorithm>
#include <cstdint>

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
    Coverage coverage;
    for (const auto& [path, text] : spec.files) {
        const auto known = spec.textIds.find(path);
        ids[path] = known != spec.textIds.end() ? known->second : contentId(text);
        const int rev = spec.revisions.count(path) ? spec.revisions.at(path) : 0;
        const auto opaque = spec.revisionIds.find(path);
        w.key(path).beginObject();
        projection::writeFileRef(w, rev, opaque != spec.revisionIds.end() ? opaque->second : "r" + std::to_string(rev), ids[path]);
        if (const auto outliner = index.outlinerOf(path); outliner && outliner->support != OutlineSupport::tree) {
            w.kv("support", supportName(outliner->support));
            countCoverage(coverage, path, *outliner);
        }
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
    index.writeJsonMembers(w, spec.eventsFrom, &spec.blockHunks, spec.turn, &coverage);
    if (spec.hunkCounts) {
        w.key("diffHunks").beginObject().kv("total", static_cast<std::int64_t>(spec.hunkCounts->total)).kv("outside", static_cast<std::int64_t>(spec.hunkCounts->outside));
        if (spec.hunkCounts->unshown != 0) w.kv("unshown", static_cast<std::int64_t>(spec.hunkCounts->unshown));
        w.endObject();
    }
    if (!spec.policies.empty()) {
        w.key("policies").beginObject();
        for (const auto& [role, id] : spec.policies) w.kv(role, id);
        w.endObject();
    }
    static const Query defaultQuery;
    const Query& selection = spec.storeQuery ? *spec.storeQuery : defaultQuery;
    // Store layers own their namesakes. A scoped-out layer cannot fall back to unfiltered items.
    std::set<std::string> names;
    for (const auto& [name, items] : spec.layers) {
        if (!spec.store || !spec.store->state().layers.contains(name)) names.insert(name);
    }
    if (spec.store) {
        for (const auto& [name, items] : spec.store->state().layers)
            if (selection.layers.empty() || selection.layers.contains(name)) names.insert(name);
    }
    bool wroteMeta = false;
    for (const auto& name : names) {
        const auto given = spec.layerMeta.find(name);
        if (given == spec.layerMeta.end()) continue;
        if (!wroteMeta) w.key("layerMeta").beginObject();
        wroteMeta = true;
        const auto& m = given->second;
        w.key(name).beginObject().kv("label", m.label).kv("description", m.description).kv("producer", m.producer).endObject();
    }
    if (wroteMeta) w.endObject();
    LinkHealthContext health;
    health.resolves = [&](const Anchor& a) {
        return a.blockId.empty() ? a.line > 0 && spec.files.contains(a.path) : index.resolve(a.blockId) != nullptr;
    };
    if (spec.storeQuery && spec.store) health.inScope = [&](std::string_view key) {
        const StoredItem* item = spec.store->item(key);
        return !item || spec.store->matches(*item, selection);
    };
    w.key("layers").beginObject();
    for (const auto& name : names) {
        w.key(name).beginArray();
        if (spec.store && spec.store->state().layers.contains(name)) {
            const auto& items = spec.store->state().layers.find(name)->second;
            int number = 0;
            for (const StoredItem* it : items) {
                ++number;
                if (!spec.store->matches(*it, selection)) continue;
                w.beginObject();
                projection::writeStoredLayerItemMembers(w, *spec.store, *it, number, selection.hiddenTagPrefixes, nullptr, &health);
                w.endObject();
            }
        } else {
            for (const auto& it : spec.layers.at(name)) {
                w.beginObject();
                projection::writeLayerItemMembers(w, it, it.number);
                w.endObject();
            }
        }
        w.endArray();
    }
    w.endObject();
    if (spec.store) w.kvRaw("store", spec.store->snapshotJson(selection));
    w.endObject();
    return std::string{w.view()};
}

namespace projection {

void writeStoredLayerItemMembers(json::Writer& w, const Store& store, const StoredItem& item, int number,
                                 std::span<const std::string> hiddenPrefixes, const Store* visibilityAuthority, const LinkHealthContext* linkContext)
{
    writeLayerItemMembers(w, item.item, number);
    writeDocumentAnchors(w, store.sourceAnchors(item));
    w.kv("source", item.source).kv("state", stateName(item.state)).key("tags").beginArray();
    for (const auto& tag : item.tags) w.str(tag);
    w.endArray();
    bool wroteLinks = false;
    for (std::size_t slot = 0; slot < item.links.size(); ++slot) {
        const auto& link = item.links[slot];
        if (hiddenStoreItem(store, hiddenPrefixes, link.key) ||
            (visibilityAuthority && (!store.item(link.key) || hiddenStoreItem(*visibilityAuthority, hiddenPrefixes, link.key)))) continue;
        if (!wroteLinks) w.key("links").beginArray();
        wroteLinks = true;
        const auto seen = store.linkReceipt(item, slot);
        const LinkHealth health = linkContext ? store.linkHealth(link, seen, *linkContext) : store.linkHealth(link, seen);
        w.beginObject().kv("kind", link.kind).kv("key", link.key).kv("health", linkHealthName(health));
        if (!seen.empty() && health != LinkHealth::elsewhere) w.kv("seen", seen);
        w.endObject();
    }
    if (wroteLinks) w.endArray();
    if (!item.detailFormat.empty()) w.kv("detailFormat", item.detailFormat);
    if (!item.data.empty()) w.kvRaw("data", item.data);
}

void writeFileRef(json::Writer& w, int revision, std::string_view revisionId, std::string_view textId)
{
    w.kv("revision", revision).kv("revisionId", revisionId).kv("textId", textId);
}

}  // namespace projection

}  // namespace sub0canvas
