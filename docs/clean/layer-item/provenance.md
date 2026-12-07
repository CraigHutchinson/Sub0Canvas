# Provenance: layer item

## 1. Sources covered

| source | used for | covered |
|---|---|---|
| `lib/include/sub0canvas/layer.hpp`, `lib/src/layer.cpp`, `lib/src/layer_json.hpp` | L6, L12, L13 | yes |
| `lib/include/sub0canvas/store.hpp` (item types) and `lib/src/store.cpp` (writers, `putLayer`) | L1 to L4, L7 to L11 | yes, the item parts only |
| `lib/src/snapshot.cpp` (layers section, `writeStoredLayerItemMembers`), `link_policy.hpp`, `source_anchor.hpp` (member shapes only) | L6, L7, L10, L14, L15 | yes |
| `lib/src/review_commands.cpp`, `lib/src/view.cpp` item writers | design table | read at the writer lines only |
| `src/model.js` (`validateTurn`, `normaliseLayers`, `normaliseTurn`) | L16 to L18 | yes |
| `lib/tests/test_store.cpp`, `test_query.cpp`; `test/model.test.js`; `test/layer-item.test.js` | marks | cited; C++ not run |
| `docs/LAYERED_DOCUMENT.md` ("Layers", "Relations", "Formats") | D1, D5, D6, L5 | yes |
| fixtures `fixtures/demo/attempt-1/layers/turn-2.json` | consumer example | yes |

Not read: the remainder of `store.cpp` (events, reducers), `claims`, `resolver`, `QUERY.md` beyond the layer operation tests, `BACKBONE.md` (the item sections), `REQUIREMENTS.md` (R-BB-3 and related).

## 2. Conflicts and defects found

| # | where | finding | settled |
|---|---|---|---|
| C1 | `src/model.js` `validateTurn` | threw on `anchors` that were not an array, on a null item, and on a null anchor, aborting the load of the whole folder, against the intent of "a malformed file is reported, not fatal" | fixed with tests (L16 to L18); found by writing the rules |
| C2 | LAYERED_DOCUMENT "Formats" | shows the item as `id, number, kind, title, detail, anchors` only; stored items add six more members and links are conditional | the code; L6, L7 |
| C3 | writers | five hand-written item writers with `id` in one and `key` in four | recorded, not changed (plan P1, P2) |

| C4 | `lib/tests/test_query.cpp:495` | asserts a link projects as `[{"kind":"discusses","key":"decision"}]`, but the current writer adds `health` (and `seen`); the test as read looks stale against `snapshot.cpp` | recorded; to settle when C++ tests run (plan P3). Not changed: not run here |
| C5 | this block's first draft | written against the tree before FD9 and FD11 landed (links without `health`, no document anchors); caught at merge | spec L7, L9, L12a updated |

## 3. Gaps

* No requirement identifiers for the item as a whole were checked (R-BB-3 covers lifecycle; the rest unread).
* C++ marks rest on reading the code and tests; they were never run here (P3).
* The key stability convention (L5) is only documented, not enforced.

## 4. Removal ledger

Nothing is removed by this change. Once accepted:

| old text | action | replaced by |
|---|---|---|
| `docs/LAYERED_DOCUMENT.md` "Formats" paragraph on the item and `layerMeta` | replace with a link | spec.md sections 3 to 5 |
| `layer.hpp` file comment pointing to LAYERED_DOCUMENT | keep; add a link to this block | |
| the `doc_layers.hpp` umbrella's file comment | none here (belongs to the layered-document block) | |
