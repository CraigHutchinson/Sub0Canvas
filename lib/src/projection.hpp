#pragma once
// The projection of the document's data into JSON: ONE definition (docs/DECISIONS.md section 5, docs/QUERY.md section 7). The snapshot
// (`layeredJson`, the bundle, `layered-doc-1`) and the live query answers (`query.hpp`, `query-1`) both write a block, a block event, an anchor, a layer item and
// a file's revision reference through these functions, so the bundle is "every query answered at once" by construction and a field added here reaches both.
// Internal: simdjson stays out of public headers.
#include "block_json.hpp"
#include "layer_json.hpp"

#include <span>

namespace sub0canvas {
class Store;
struct StoredItem;
struct LinkHealthContext;
}

namespace sub0canvas::projection {

/// The three members that name a file at a revision, written into the caller's open object: `revision`, `revisionId`, `textId`.
void writeFileRef(json::Writer& w, int revision, std::string_view revisionId, std::string_view textId);

/// A stored layer item also carries its state, tags, links and producer data.
/// With a scope visibility authority, both endpoints must belong to the scoped store and be visible at the full cut.
void writeStoredLayerItemMembers(json::Writer& w, const Store& store, const StoredItem& item, int number,
                                 std::span<const std::string> hiddenPrefixes, const Store* visibilityAuthority = nullptr,
                                 const LinkHealthContext* linkContext = nullptr);

}  // namespace sub0canvas::projection
