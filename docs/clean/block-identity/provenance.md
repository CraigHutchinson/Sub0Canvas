# Provenance: block identity

## 1. Sources covered

| source | used for | covered |
|---|---|---|
| `lib/include/sub0canvas/block_index.hpp`, `hunks.hpp`, `body_store.hpp`, `content_id.hpp` | the interface and vocabulary | yes |
| `lib/src/block_index.cpp`, `hunks.cpp`, `body_store.cpp`, `block_json.hpp` | every rule | yes |
| the update order of `app/sub0canvas.cpp` and `lib/src/revision_index.cpp` | S3, S15, S17 | at those points |
| T1 to T6 | the marks | at the assertions cited |
| `docs/LAYERED_DOCUMENT.md` "Block identity", "History and traceability", "Formats", "Hunk ranges" | reasons, formats | yes |
| `docs/SCALE.md` 4, 5, 6.3 | the compact index, costs, planned work | yes |
| `docs/BLOCK_DISCOVERY.md` 4.6 | the change of reader | yes |
| `docs/REQUIREMENTS.md` R-ID-1 to 11, R-BLK-10, R-SCALE-1 to 4 | status | yes |
| `docs/DECISIONS.md` section 3, `docs/BACKBONE.md` A2, A16 | the id scheme | the rows on block ids |

Not read: the coverage report in `block_index.cpp` (R-BLK-16, block discovery's), `app/file_body_store.cpp` (the capture and lifetime block).

## 2. Conflicts between sources and the code

| # | where | conflict | settled |
|---|---|---|---|
| C1 | `docs/DECISIONS.md` 3, `docs/BACKBONE.md` A16, section 6 and `index.root`, `docs/SCALE.md` 6.3, the header | every clone replaying the same history derives the same ids; the producers give no birth revision, so the ids depend on where the replay starts | sentences qualified; the fix is plan P1 |
| C2 | `app/sub0canvas.cpp` | a function moved to a file read earlier got a new id in a snapshot and kept it in the history replay | fixed in this change: S15, T6 |
| C3 | `block_index.hpp` | rule 1 was stated as the same signature; the code needs the name too | comment fixed |
| C5 | the change of reader (`block_index.cpp`) | an id unplaced by a new reader stayed unplaced after its code was deleted | fixed in this change: S23, T2 |
| C6 | the header, `docs/LAYERED_DOCUMENT.md` | revival was stated as the same signature; the code needs the name too | fixed |
| C4 | `docs/LAYERED_DOCUMENT.md` "Scope of an index" | says an index lives for one attempt; the producers build one per run | the code: spec section 11 |

Owners drawn by the Opus review: the coverage report is block discovery's; `BodyStore` is capture and lifetime's; `content_id` is the foundations block's.

## 3. Gaps no source covers

* No stated bound on the events or retired records an index may hold.
* No promise about ids across releases of this library: a changed rule or hash changes them.

## 4. Removal ledger

Nothing is removed until the block is accepted.

| old text | remove when | replaced by |
|---|---|---|
| `docs/BLOCK_DISCOVERY.md` (all that is left of it, 4.6) | accepted | spec section 4 |
| `docs/LAYERED_DOCUMENT.md` "Block identity" and "Hunk ranges" | accepted | spec sections 3 and 8, design D1, D2 |
| `docs/SCALE.md` 6.3 "What changed" | accepted | design D4, D6; the measurements stay |
