# Design: layer item

## The five representations

The item is one idea written five ways. Every difference below is read from the code (2026-12-07, after link health and document anchors landed).

| form | where | identity | members | purpose |
|---|---|---|---|---|
| `LayerItem` + `Anchor` | `layer.hpp` | `key` | layer, number, kind, title, detail, anchors, key | what a flat producer hands over |
| `StoredItem` | `store.hpp` | `item.key` | the `LayerItem` plus source, data, detailFormat, state, tags, links, document anchors (held by the store state), created, updated, lastTransition | what the store holds |
| layered-doc `layers[]` item | `snapshot.cpp` (`writeLayerItemMembers`, `writeStoredLayerItemMembers`) | `id` | L6 or L7 | the interchange read by tools and the viewer; the same writer serves `query-1` |
| `store-snapshot-1` item | `store.cpp` lines near 458 and 959 | `key` | adds created/updated authorship, transitions; always writes `links` and `tags` | the store's own state for existing consumers |
| review output and session item | `review_commands.cpp` near 143, `view.cpp` near 729 | `key` | commands' and sessions' own subsets | the `review-1` and views surfaces |
| viewer item | `src/model.js` | `id` | the interchange item, with defaults filled (L17) | what the shell reads |

Five places write item members by hand; none calls another. A new member must be added in each that should carry it.

## Decisions

**D1. Identity is separate from number.** A number is a place (and changes when an item is added before it); the key persists. The model reads and prompts use numbers (`READ ISSUE n`), tools use keys. (LAYERED_DOCUMENT, "Formats".)

**D2. The projection is a function of the item and a policy, not of the store.** `layers[]` is written by one function pair shared by snapshots and `query-1`, so a viewer and a query client see the same item (test_query.cpp:400). The other three writers (above) are the unconsolidated remainder: [plan.md](plan.md) P2.

**D3. A store layer owns its name.** If a store holds a layer, a flat layer of that name never leaks through a scoped projection (L15). The alternative, merging flat and stored items, would let a hidden item reappear.

**D4. `data` is open.** Kind-specific fields (coverage, durations, a project field) travel as one JSON object that the library does not interpret. The cost is that no schema checks it; selectors in views read it by path.

**D5. Links are stated by the source item.** A link belongs to the item that states it (`kind`, target `key`), and the store derives the reverse index. The alternative, a separate relation record, was not needed: links are items' own facts and so follow the item's visibility (L10).

**D6. Anchors, not lines, bind an item to code.** An item names a block id when it can, and carries a path and line only as the fallback. Resolving needs the block index; holding an anchor does not (`layer.hpp`). This is what lets an item survive edits.

**D7. The viewer is tolerant, the writer is strict.** Writers emit a fixed shape; the reader fills defaults and drops what it cannot use, reporting each. Strict validation of old or foreign files would reject whole documents for one bad item.

## Known limits

* The two names for identity (`key`, `id`) and five writers are inconsistency, not design (plan P1, P2).
* `StoredItem::touchedBy` is a mutable scratch field of the store that sits on the public item type (read in `store.hpp`): a layering smell, noted for the store block.
* `number` for a flat layer is trusted as supplied; nothing checks it is unique or ordered.
* The item has no version of its own; evolution goes through the document's schema name.
