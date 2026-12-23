# Specification: layer item

Marks: `[built: <test>]` names a test that passes and was seen failing with the rule's code broken. A test is named by its file and the opening words of its block comment, or by what the block sets up:
`T13` is `test/layer-item.test.js`; `store`, `query` and `doc` are `lib/tests/test_store.cpp`, `test_query.cpp` and `test_doc_layers.cpp`.
`[built, no test]` is built (read in the code) and no test seen fails without it. `[planned]` is not built.

## 1. Vocabulary

* **Layer**: a named, ordered list of items within a document turn (`issues`, `review`, `prose`, ...).
* **Flat layer**: items a producer hands over as `LayerItem` values and nothing more. **Store layer**: items held by the store, which add lifecycle, tags, links and data.
* **Key**: an item's identity. **Number**: its place in the layer now.
* **Anchor**: one place an item belongs to. **Layer meta**: what a layer says about itself.

## 2. Identity and numbering

* **L1** An item's identity is its key, a non-empty string. The member is named `key` in the C++ types, `store-snapshot-1`, `review-1` item output and view sessions, and **`id`** in the `layers` of a layered-doc snapshot, a snapshot with a store and the `query-1` layer projection. [built: store "A layered document carries the store" and "The bytes of a one-item snapshot"; `test_agent_smoke` (`review-1` output) and `test_views_sessions` (view sessions)]
* **L2** The store refuses an item offered with an empty key or with `data` that is not a JSON object, and counts it as `rejected`. [built: store "R-EXP-2" (empty key, unparseable data) and the `putItem` block (`[1]` as data)]
* **L3** `number` is the item's 1-based place in its layer. For a store layer it is derived and a producer's value is ignored; for a flat layer it is the producer's value.  It is theirs to keep distinct: nothing checks it. [built: store "A flat item keeps the number" and "A layered document carries the store"]
* **L4** A store layer numbers the **whole** layer, including items a scoped projection leaves out: an item keeps its number when its neighbours are filtered. [built: store "A layered document carries the store"]
* **L5** A key is stable across turns while the number changes. Producers choose keys to make it so (the issues layer uses `issues/test/<name>` for a failing test and `issues/<kind>/<hash of the message without numbers>` for a diagnostic). The library cannot tell a changed key from a new item, so stability is the producer's duty; the mock squad checks it for the issues layer (the `issue` expectation of `g4-rename-resign-move`, which fails when a key differs between turns). [built: `test_consumer_contract` (the g4 identities hold, and a re-keyed issue is reported)]

## 3. Members

* **L6** A **flat** item projects as `id`, `number`, `kind`, `title`, `detail`, `anchors` (an array, possibly empty). [built: doc "R-FMT-3"; query "R-AUTH-17"]
* **L7** A **store** item projects the L6 members and adds, in this order: `sourceAnchors` (only when the item has any; L12a), `source` (the adapter that produced it), `state`, `tags` (always an array, possibly empty), `links` (**only** when at least one link is visible),
  `detailFormat` (only when not empty) and `data` (only when not empty; a raw JSON object, kind-specific). [built: store "The order of a stored item's members"; query, the `deficiencies` layer and "R-AUTH-17" (absent optional members)]
* **L8** `state` is one of `open`, `held`, `done`, `verified`, `dropped`. A further state, *orphaned*, is derived from whether the anchors resolve and is never stored or projected as a stored value. [built: store "R-BB-3"]
* **L9** A link is stated by the item about the item named by `key`, which may be in another layer or another source. `kind` is an open string; the conventions are `duplicates`, `causes`, `fixes`, `implements`, `discusses`, `blocks`, `partOf`, `repliesTo`, `supersedes`, `tests`, `documents`. The core treats none specially.
  In a store projection a link is `{kind, key, health}` and, when the link has a receipt and `health` is not `elsewhere`, also `seen`. `health` is one of `ok`, `stale`, `retired`, `missing`, `elsewhere`, `unversioned`; how it is derived is the link-policy contract, not this block.
  [built: query, the `deficiencies` layer (`kind`, `key`, `health`, `seen`); store "The order of a stored item's members" (no `seen` when `elsewhere`)]
* **L10** A projection omits a link whose target the hidden-tag policy hides; where a separate visibility authority is given it also omits a link whose target is absent from the store or hidden by the authority. [built: query, the `deficiencies` layer (hidden target); `test/provider.test.js` "indexed source publications retain every exact same-turn version" (visibility authority: target absent, and target tagged from another scope)]
* **L11** `detailFormat` is `text` (the default, written as no member) or `markdown`. [built: query, the `deficiencies` layer (`markdown` carried; absent when empty). The value is open: the store keeps any string and a reader draws an unknown one as `text` (DECISIONS 9)]

## 4. Anchors and layer meta

* **L12** An anchor projects `blockId`, `path`, `line` and `confidence` (`exact`, `suspect` or `none`), plus `column` only when positive and `endLine` with `endColumn` only when `endColumn` is positive (the end column is just past the last character). `blockId` names the block when the place lies in one; otherwise `path` and `line` are of the revision the item was found in. [built: doc "R-FMT-3"; query, the first `issues` page (no `column` of 0)]
* **L12a** A **document anchor** is `{document, source}`: a source address (`path`, `revision`, quoted text with context, line, column, range, optional `blockId` and `textId`) qualified by the identity space (`document`) in which it was made. It must have a non-empty `document`, `source.path` and `source.revision`, or the store refuses it.
  Its members and their resolution belong to the anchors block. [built: store, the `DocumentAnchor` block that opens `main`]
* **L13** An item has any number of anchors (one item at twenty call sites is one item with twenty anchors). The first is the primary. No anchors means nowhere known. [built: store "A flat item keeps the number" (every anchor, in order); query "R-AUTH-17" (an empty array); `test/model.test.js` "1-N" (the viewer)]
* **L14** Layer meta is `{label, description, producer}` per layer and is written only for layers in the snapshot that were given one. [built: doc "R-FMT-3"]
* **L15** A store layer owns its name in a snapshot: a flat layer of the same name is not used. A scoped-out store layer never falls back to unfiltered flat items. [built: store "A layered document carries the store"; query, the scoped `deficiencies` projection]

## 5. Reading in the viewer

* **L16** A turn's `layers` must be an object whose values are arrays. Each item must be a record with a non-empty string `id` and an `anchors` array; an anchor must be a record and its `confidence`, when present, one of `exact`, `suspect`, `none`. Anything else is reported, never thrown. Unknown fields are allowed. [built: T13]
* **L17** Loading fills: `number` (the item's place in the layer when absent or not an integer), `tags` (the strings among them, else none), `links` (only records with string `kind` and `key`), and each anchor's `blockId` (`''`), `path` (`''`), `line` (0) and `confidence` (`none`). Each valid `sourceAnchors` entry (a string `document` and a string `source.path`, both non-empty) is appended to the item's `anchors` as `{document, source, path, line, column, placement}`, with `line` and `column` defaulting to 0; an invalid entry is skipped; `placement` is null unless the read is a scoped overlay that carries one. Unknown member values are kept. Layer meta texts default to `''`. [built: T13 for the flattening; the scoped placement read built, no test]
* **L18** A malformed item or anchor is dropped on load and reported as a problem; its neighbours stay, and an item with non-array anchors loads with none. A layer whose value is not an array loads empty. [built: T13]

## 6. Not provided

A version on the item itself (the document's `layered-doc-1` is the version), a revision history of an item (that is the event log), a key or number schema enforced by the library, one projection function for all writers (design D2), and a typed `data` schema (open by design, D4).

## Requirements

Which rules meet each need of [REQUIREMENTS.md](../../REQUIREMENTS.md); `open` names what is not met. Checked by `tools/trace/`.

| requirement | rules | open |
|---|---|---|
| R-ITEM-1 | L3, L4 |  |
| R-ISS-3 | L13 |  |
| R-ISS-5 | L5 |  |
| R-FMT-3 | L1, L6, L12, L14 | plan P1: two names |
| R-VWR-1 | L16, L18 |  |
| R-VWR-4 | L13 |  |
| R-VWR-5 | L1 |  |
| R-BB-3 | L8 |  |
| R-BB-10 | L10, L15 |  |
| R-AUTH-17 | L6, L7 |  |
| R-EXP-2 | L2, L7 |  |
| R-COL-2 | L9 |  |
