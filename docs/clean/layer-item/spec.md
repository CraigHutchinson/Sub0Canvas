# Specification: layer item

Marks: `[built: T13]` is shown by `test/layer-item.test.js` (run in this session). `[built (C++): <file:line>]` is enforced by C++ and the cited C++ test is read, **not run** (the toolchain here lacks C++23).
`[built, no test]` is built (read in the code) and no test seen fails without it. `[planned]` is not built.

## 1. Vocabulary

* **Layer**: a named, ordered list of items within a document turn (`issues`, `review`, `prose`, ...).
* **Flat layer**: items a producer hands over as `LayerItem` values and nothing more. **Store layer**: items held by the store, which add lifecycle, tags, links and data.
* **Key**: an item's identity. **Number**: its place in the layer now.
* **Anchor**: one place an item belongs to. **Layer meta**: what a layer says about itself.

## 2. Identity and numbering

* **L1** An item's identity is its key, a non-empty string. The member is named `key` in the C++ types, `store-snapshot-1`, `review-1` item output and view sessions, and **`id`** in the `layers` of a layered-doc snapshot, a snapshot with a store and the `query-1` layer projection. [built (C++): test_store.cpp:316, 649; test_query.cpp:400]
* **L2** The store refuses an item offered with an empty key or with `data` that is not a JSON object, and counts it as `rejected`. [built, no test]
* **L3** `number` is the item's 1-based place in its layer. For a store layer it is derived and a producer's value is ignored; for a flat layer it is the producer's value. [built (C++): test_store.cpp:147]
* **L4** A store layer numbers the **whole** layer, including items a scoped projection leaves out: an item keeps its number when its neighbours are filtered. [built (C++): test_store.cpp:397]
* **L5** A key is stable across turns while the number changes. Producers choose keys to make it so (the issues layer uses `issues/test/<name>` for a failing test and `issues/<kind>/<hash of the message without numbers>` for a diagnostic). [planned: no producer in this repository enforces it; the convention is recorded in LAYERED_DOCUMENT]

## 3. Members

* **L6** A **flat** item projects as `id`, `number`, `kind`, `title`, `detail`, `anchors` (an array, possibly empty). [built (C++): test_store.cpp:649]
* **L7** A **store** item projects the L6 members and adds, in this order: `sourceAnchors` (only when the item has any; L12a), `source` (the adapter that produced it), `state`, `tags` (always an array, possibly empty), `links` (**only** when at least one link is visible),
  `detailFormat` (only when not empty) and `data` (only when not empty; a raw JSON object, kind-specific). [built (C++): test_query.cpp:400, 495, 497; the `sourceAnchors` member read from `snapshot.cpp`, no test seen]
* **L8** `state` is one of `open`, `held`, `done`, `verified`, `dropped`. A further state, *orphaned*, is derived from whether the anchors resolve and is never stored or projected as a stored value. [built, no test]
* **L9** A link is stated by the item about the item named by `key`, which may be in another layer or another source. `kind` is an open string; the conventions are `duplicates`, `causes`, `fixes`, `implements`, `discusses`, `blocks`, `partOf`, `repliesTo`, `supersedes`, `tests`, `documents`. The core treats none specially.
  In a store projection a link is `{kind, key, health}` and, when the link has a receipt and `health` is not `elsewhere`, also `seen`. `health` is one of `ok`, `stale`, `retired`, `missing`, `elsewhere`, `unversioned`; how it is derived is the link-policy contract, not this block.
  [built (C++): test_store.cpp:202 for the links; test_query.cpp:495 for the member shape as it stood before `health` (that line is now stale, see provenance); `health` and `seen` members read from `snapshot.cpp`, no test seen]
* **L10** A projection omits a link whose target the hidden-tag policy hides; where a separate visibility authority is given it also omits a link whose target is absent from the store or hidden by the authority. [built, no test]
* **L11** `detailFormat` is `text` (the default) or `markdown`. [built (C++): test_store.cpp:222; test_query.cpp:497]

## 4. Anchors and layer meta

* **L12** An anchor projects `blockId`, `path`, `line` and `confidence` (`exact`, `suspect` or `none`), plus `column` only when positive and `endLine` with `endColumn` only when `endColumn` is positive (the end column is just past the last character). `blockId` names the block when the place lies in one; otherwise `path` and `line` are of the revision the item was found in. [built, no test]
* **L12a** A **document anchor** is `{document, source}`: a source address (`path`, `revision`, quoted text with context, line, column, range, optional `blockId` and `textId`) qualified by the identity space (`document`) in which it was made. It must have a non-empty `document`, `source.path` and `source.revision`, or the store refuses it.
  Its members and their resolution belong to the anchors block. [built, no test]
* **L13** An item has any number of anchors (one item at twenty call sites is one item with twenty anchors). The first is the primary. No anchors means nowhere known. [built (C++): test_store.cpp:317 for an empty array; many-anchor items by test/model.test.js "1-N"]
* **L14** Layer meta is `{label, description, producer}` per layer and is written only for layers in the snapshot that were given one. [built, no test]
* **L15** A store layer owns its name in a snapshot: a flat layer of the same name is not used. A scoped-out store layer never falls back to unfiltered flat items. [built, no test]

## 5. Reading in the viewer

* **L16** A turn's `layers` must be an object whose values are arrays. Each item must be a record with a non-empty string `id` and an `anchors` array; an anchor must be a record and its `confidence`, when present, one of `exact`, `suspect`, `none`. Anything else is reported, never thrown. Unknown fields are allowed. [built: T13]
* **L17** Loading fills: `number` (the item's place in the layer when absent or not an integer), `tags` (the strings among them, else none), `links` (only records with string `kind` and `key`), and each anchor's `blockId` (`''`), `path` (`''`), `line` (0) and `confidence` (`none`). Each valid `sourceAnchors` entry (a string `document` and a string `source.path`, both non-empty) is appended to the item's `anchors` as `{document, source, path, line, column, placement}`, with `line` and `column` defaulting to 0; an invalid entry is skipped; `placement` is null unless the read is a scoped overlay that carries one. Unknown member values are kept. Layer meta texts default to `''`. [built: T13 for the flattening; the scoped placement read built, no test]
* **L18** A malformed item or anchor is dropped on load and reported as a problem; its neighbours stay, and an item with non-array anchors loads with none. A layer whose value is not an array loads empty. [built: T13]

## 6. Not provided

A version on the item itself (the document's `layered-doc-1` is the version), a revision history of an item (that is the event log), a key or number schema enforced by the library, one projection function for all writers (design D2), and a typed `data` schema (open by design, D4).
