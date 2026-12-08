# Block map

The list of blocks the clean-room documentation will cover, how they relate to the code's modules, what looks incoherent, and the order to write them in.
**A block is a documentation unit with one contract; it is not the same as a build module.** A block may be a whole module, part of one, or code in several
places (C++, JavaScript, Wasm). Where a module is the wrong size, the block map can be right first; the code follows only by a separate, owner-approved change
([../MODULES.md](../MODULES.md) section 2).

Evidence marks: **measured** (counted from the tree on 2026-12-05, `cmake/modules.cmake` and `wc -l`), **read** (seen in the source), **inferred** (from names and sizes; confirm when the block is written).

## 1. Measured facts the map rests on

| module | files | lines | own test lines | uses | used by |
|---|---|---|---|---|---|
| `review` | 13 | 4,505 | 2,227 | 9 | 1 |
| `store` | 7 | 2,297 | 1,180 | 3 | 4 |
| `folding` | 7 | 1,926 | 467 | 4 | 3 |
| `replies` | 9 | 1,774 | 1,086 | 3 | 2 |
| `blocks` | 11 | 1,629 | 503 | 1 | 3 |
| `identity` | 9 | 1,597 | 475 | 2 | 4 |
| `query` | 2 | 1,004 | 1,096 | 4 | 0 |
| `history` | 6 | 741 | 761 | 4 | 1 |
| `document` | 4 | 630 | 740 | 5 | 1 |
| `commands` | 2 | 511 | 152 | 6 | 0 |
| `support` | 4 | 472 | 0 | 0 | 15 |
| `view_definition` | 2 | 454 | 0 | 2 | 0 |
| `log`, `git`, `envelope`, `source`, `table_reader`, `layers` | 2 to 4 each | 81 to 326 | 0 to 77 | 0 to 2 | 1 to 5 |

Outside the modules: `app/` 6,356 lines (not module-enforced; includes private library headers, BACKLOG item 17c); `src/*.js` 4,275 lines, of which `src/view.js` is 1,813;
`protocol/` and `wasm/` (native block-table frames and three decoders); `python/`; `consumer/mock_squad`; `tools/`, `perf/`, `bench/`.

## 2. The blocks

Written bottom-up, so a block cites only blocks above it. `Docs today` names the existing documents that hold its material (sources to reconcile, not to copy).

| # | block | code it owns | docs today | size | state |
|---|---|---|---|---|---|
| B1 | **foundations**: hashing, JSON helpers, scanning, reply framing; the request/response envelope | `support`, `envelope` | [../BACKBONE.md](../BACKBONE.md) (envelope), `AGENTS.md` | small | not started |
| B2 | [**layer item**](layer-item/README.md): the item (identity, number, anchors, state, tags, links, data), its JSON forms and the viewer's reading | `layers`; item types in `store`; item writers in `snapshot.cpp`; item reading in `src/model.js` | [../LAYERED_DOCUMENT.md](../LAYERED_DOCUMENT.md) | small | **captured** |
| B3 | **block discovery**: finding the blocks of a file behind the provider seam, region markers, outline targets, declared and used names, and the identity setting (which blocks carry identity) | `blocks`, `treesitter/`, `app/document_config`, `app/names` | [block-discovery/](block-discovery/README.md) | medium | accepted |
| B4 | [**block identity**](block-identity/README.md): stable ids across revisions and changed lines | `identity` | [block-identity/](block-identity/README.md) | medium | captured |
| B5 | **canvas and replies**: the revisioned document, transactions, edits, skeletons, turn control | `replies` | [../CANVAS.md](../CANVAS.md), [../AGENT_REVIEW.md](../AGENT_REVIEW.md) | medium | not started |
| B6 | **folding**: targets, detail levels, budget, annotations, region views; saved views | `folding`, `view_definition`, `src/saved-views.mjs`, `src/fold-lab*` | [../FOLDING.md](../FOLDING.md) (924 lines), [../VIEWS.md](../VIEWS.md) | large | not started |
| B7 | **log and store**: the event envelope, the log seam, the store folded from events, inboxes, activity | `log`, `store` | [../BACKBONE.md](../BACKBONE.md) (756 lines) | large | not started |
| B8 | **layered document**: the snapshot, the projection, layer text for a model, the `layered-doc-1` format | `document`, `src/model.js` | [../LAYERED_DOCUMENT.md](../LAYERED_DOCUMENT.md) | small | not started |
| B9 | **query**: `query-1` | `query` | [../QUERY.md](../QUERY.md) | medium | not started |
| B10 | **git source and history**: the document source seam, git reads, the per-scope revision index, block tables | `source`, `git`, `history`, `table_reader`, `app/git_source*`, `app/history.cpp` | [../GIT_SOURCE.md](../GIT_SOURCE.md), [../SCALE.md](../SCALE.md) | medium | not started |
| B11 | **anchors and resolver**: where an item points, and finding it again | `review` (anchor, resolver) | [../BACKBONE.md](../BACKBONE.md), [../LAYERED_DOCUMENT.md](../LAYERED_DOCUMENT.md) | medium | not started |
| B12 | **claims**: who holds a block, through renames and merges | `review` (claims) | [../BACKBONE.md](../BACKBONE.md), [../AGENT_REVIEW.md](../AGENT_REVIEW.md) | medium | not started |
| B13 | **views and sessions**: pinned and tip workers, refresh forms, containment | `review` (view, session) | [../VIEWS.md](../VIEWS.md) | large | not started |
| B14 | **durable stores and capture lifetime**: directory log, git-ref log, archives, body store, scope sealing and removal | `app/file_*`, `app/git_ref_*`, `app/scope_*`, `app/source_publication*`, `review` (scope_removal) | [../sessions/capture-and-lifetime.md](../sessions/capture-and-lifetime.md), [../AGENT_REVIEW.md](../AGENT_REVIEW.md) | large | not started |
| B15 | **agent review**: `review-1` commands and the CLI | `commands`, `app/review_cli.cpp` | [../AGENT_REVIEW.md](../AGENT_REVIEW.md) | medium | not started |
| B16 | **native protocol**: block-table frames, the Wasm reader, the C++26 verifier | `protocol/`, `table_reader`, `wasm/` | [../NATIVE_PROTOCOL.md](../NATIVE_PROTOCOL.md) | small | not started |
| B17 | **viewer shell and provider seam** (the [one-viewer plan](../sessions/viewer-consolidation.md) is active work on it: capture after its steps settle or record what is planned): mounting, routing, retained panes, the provider contract, follow, replay, live text | `src/view.js`, `src/provider.js`, `index.html` | [../sessions/canvas-front-door.md](../sessions/canvas-front-door.md), [../K0.md](../K0.md), [../AUTHORING.md](../AUTHORING.md) | large | not started |
| B18 | [**views and extensions**](views-and-extensions/README.md) | `src/extensions.js`, `src/graph.js`, renderer registry | [../EXTENSIONS.md](../EXTENSIONS.md) | small | **drafted and merged** |
| B19 | **native and desktop viewers; the Python binding** | `app/desktop*`, `python/` | [../GIT_SOURCE.md](../GIT_SOURCE.md), `README.md` | medium | not started |
| B20 | **consumers**: the mock squad, the consumer contract, the synthetic mirror | `consumer/`, `tools/mirror/` | [../MOCK_SQUAD.md](../MOCK_SQUAD.md), [../MIRROR.md](../MIRROR.md), [../INTEGRATION.md](../INTEGRATION.md) | medium | not started |
| B21 | **engineering system**: module and boundary checks, area gates, the scale harness, performance gate | `cmake/`, `tools/check_*`, `perf/`, `bench/` | [../MODULES.md](../MODULES.md), [../TESTING.md](../TESTING.md), [../SCALE.md](../SCALE.md) | medium | not started |

`app/` appears in four blocks (B10, B14, B15, B19), which is itself a finding (M6).

## 3. Coherence findings

Each is a proposal. The block map already treats the proposed shape; the code stays as it is until the owner decides.

| # | finding | evidence | proposal | cost | settles |
|---|---|---|---|---|---|
| M1 | `review` is five concerns in one module | measured: 4,505 lines (24% of the library), 13 files, 9 dependencies; read: `scope_removal.hpp` is pure planning of segment removal, a storage-lifetime concern that includes `claims.hpp`, `event.hpp`, `store.hpp` | split into anchors and resolver, claims, views and sessions; move scope removal with the capture-lifetime code (B14). Blocks B11 to B14 follow it | medium; dependencies point upward only if done carelessly (claims read the block index's events, MODULES section 1) | owner |
| M2 | `app/` is 6,356 lines outside any enforced module and mixes four blocks | measured; read in MODULES section 3 and BACKLOG item 17c (private headers included from `app/`) | split `app/` into directories that match B10, B14, B15, B19 and give each a target; fix 17c while moving | large, mechanical | owner, with BACKLOG item 18 |
| M3 | `src/view.js` is 1,813 lines holding the shell, follow, replay, live text and the renderer registry; JavaScript has no enforced modules | measured; read: route state, focus and replay messages, stream phases and graph live marks all in one file | split by B17's parts (shell, follow, replay, live text, renderers) behind the existing `mount` interface, with a JavaScript boundary check like `check_modules` | medium | owner |
| M4 | `store` mixes the store, inboxes, durable activity projections and tag visibility | measured: 2,297 lines, 7 files; inferred concerns from file names | document as one block (B7) with three parts first; split the module only if the documentation shows separate contracts | low until B7 is written | B7's design file |
| M5 | `doc_layers.hpp` still re-exports everything that moved out of it | read: MODULES section 1 says so; it includes 14 headers | legacy debt: list in B8's removal ledger, remove when callers include precise headers | small | B8 |
| M6 | `layers` is 81 lines with five dependents and no tests of its own | measured | document as the foundation block B2 and give it its own tests as part of capturing it | small | B2 |
| M7 | `view_definition` (saved views) is 454 lines with no dependents and no module-level tests; its JavaScript and tool halves live in `src/` and `tools/` | measured; read from `cmake/modules.cmake` | keep as a part of B6, not its own block; give it tests with B6 | small | B6 |
| M8 | existing docs are organised by feature, code by module | measured: `FOLDING.md` 924 lines and `BACKBONE.md` 756 each cross several modules | the block map is the join: each block lists the documents it draws from; confirm the mapping of each long document's sections when its first block is written | none | process |
| M9 | `blocks` carries both discovery (providers, Tree-sitter) and the region markers laid over blocks | read from `cmake/modules.cmake` (`markers.cpp`) | settled: markers are a part of B3 ([spec](block-discovery/spec.md) section 6); no separate contract showed | low | B3 |
| M11 | the layer item is one idea written five ways, so the block is the item, not the `layers` module | read: `layer.hpp`, `store.hpp`, `snapshot.cpp`, `store.cpp` near 458 and 959, `review_commands.cpp` near 143, `view.cpp` near 729, `src/model.js`; identity is `id` in one writer and `key` in four | captured as B2; consolidate the writers ([layer-item plan](layer-item/plan.md) P1, P2) | medium | owner for the name |
| M10 | reply framing is the contract for model replies but lives in `support` (shared by `folding`'s `outline.cpp` and `replies`) | read: four files include `reply_framing.hpp` | document in B5 as its owner, noting the physical home; no move | none | B5 |

## 4. Order of work

Principle: **bottom-up so blocks cite blocks, small ones first to prove the template, and the blocks a consumer needs soonest ahead of the rest.** Each is one change, one PR.

| order | block | why now |
|---|---|---|
| 1 | B2 layer item | smallest; every later block uses items; the pilot (B18) already assumed its vocabulary. **Done** |
| 2 | B17 viewer shell and provider seam | the pilot depends on it; the front-door milestone is live; M3 benefits from the spec first |
| 3 | B3 block discovery | feeds identity, folding and Sub0Squad's main use. **Done** |
| 4 | B4 block identity | next layer up. **Done** |
| 5 | B5 canvas and replies | Sub0Squad's other main use |
| 6 | B7 log and store, then B11 to B14 | the backbone; written after M1 is decided so they are not redone |

Deferred until their code settles: B6 (folding is being reworked, F4 to F8), B10 and B14 (the capture-lifetime work is open), B20 and B21.

## 5. Naming

This section is about **module and concept** names. The product's own name (the candidate *Mylar*) is a separate owner decision ([../BACKLOG.md](../BACKLOG.md) item 26); the block names here do not depend on it.

Module names are build targets consumers can link (`sub0canvas::<module>`), so a rename is a breaking change for any consumer that links a part (the squad links the whole). These are proposals for the owner; the blocks use descriptive names meanwhile.
Marks as in section 1.

| # | name | ambiguity | proposal |
|---|---|---|---|
| N1 | `review` module | none of its files is about the `review-1` protocol or the review layer: anchors, resolver, claims, views, sessions, scope removal (read from `cmake/modules.cmake`) | rename with the split (M1): `anchors`, `claims`, `sessions` and so on |
| N2 | `commands` module | holds only the `review-1` commands (read) | `review_commands`, or merge into the agent-review block's module |
| N3 | **view** | five meanings: `lib/src/view.cpp` (saved and pinned views, sessions), module `view_definition` (saved selections), `src/view.js` (the viewer shell), `view-spec-1` (a drawn view), `test_views.cpp` (a replies-module test) | one word per meaning: *session* or *pin* for `view.cpp`, *saved selection* for `view_definition`, *shell* for `view.js`, *view spec* kept |
| N4 | `replies` module | holds the revisioned canvas, edits, skeletons and turn control; the name covers one part (read) | `canvas`, with reply handling as a part |
| N5 | `document` module | is the snapshot writer, the projection and layer text; the document model itself is the canvas (read) | `snapshot` or `projection` |
| N6 | outline / fold / blocks | `outline.cpp` (the largest file, 1,190 lines) lives in module `folding`; `blocks` has `outline_targets.hpp` (measured, read) | B3's capture found `outline_targets.hpp` private to the providers, so it stays in `blocks`; where `outline.cpp` belongs is B6's to decide |
| N7 | `log` and `store` | the family has Sub0Log and Sub0Fabric's own log and store; the same words mean different packages (DECISIONS section 5) | qualify in docs; rename only if consumers confuse them |
| N8 | `identity` module | means *block* identity; items also have identity (the key) | `block_identity` |
| N9 | `layers` module | holds only the flat item types (81 lines) while "layer" also names store layers | `layer_item` |
| N10 | `support` | a grab bag: hash, JSON, scan (including block-name splitting) and reply framing (a replies rule) | split by concern, or accept as foundations (B1) and document each part |
| N11 | `source` | three meanings: the document source seam, an item's `source` field (the adapter), and a source publication (a body of source text) | *document source* for the seam; keep the other two as named |
| N12 | `history` | the per-scope revision index and block tables, while `history` is also a CLI command and per-block history | `revision_index` |
| N13 | `textId` | a 64-bit hash in `BlockIndex::textId`, a git blob id in a snapshot's `textId` and `texts` (read) | `textKey` for the first (a public change: owner); the second is a content id |

## 6. Legacy, duplication and consolidation candidates

A register for **follow-up reviews**, not instructions. Each needs its own review before any change, and none is part of the documentation work. `Evidence` as in section 1.

| # | what | where | evidence | action to review |
|---|---|---|---|---|
| D1 | five hand-written item-member writers, identity named `id` in one and `key` in four | `lib/src/layer.cpp`, `store.cpp` (two), `review_commands.cpp`, `view.cpp` | measured by grep | consolidate into one writer with profiles ([layer-item plan](layer-item/plan.md) P2) |
| D2 | `git cat-file --batch` implemented three times, plus single-blob `cat-file blob` three more times | `app/git_ref_log.cpp:96`, `app/git_source.cpp:344`, `app/sub0canvas.cpp:106` (batch); `git_ref_document.cpp`, `git_source.cpp:258`, `review_cli.cpp` (blob) | measured by grep | one reader with a size limit (MODULES section 3, BACKLOG 17d) |
| D3 | three git-runner wrappers with different names and shapes: `runGit`, `run`, `git` | `app/git_ref_*`, `review_cli`; `git_source.cpp`; `sub0canvas.cpp` | measured by grep | one runner, preferably Sub0Platform's argument-vector runner (BACKLOG 17d) |
| D4 | the "is this block a function" test is repeated in two places and both leave out `command`; the squad copies `leaf()` twice | `canvas.cpp`, `outline.cpp`; Sub0Squad | read in BACKLOG ("2026-12-04 review") | one predicate and one exported helper |
| D5 | `scan::leafName` splits on `.` for every provider, which cuts Markdown headings and dotted CMake labels | `lib/src/layer_text.cpp`, `revision_index.cpp`, `scan.hpp` | read in BACKLOG; uses seen by grep | split only where a provider's names are qualified (a behaviour fix, then a refactor) |
| D6 | `doc_layers.hpp` re-exports everything that moved out of it | `lib/include/sub0canvas/doc_layers.hpp`, 14 includes | measured; MODULES section 1 | remove when callers include precise headers |
| D7 | `app/` includes private library headers | `app/` (6,356 lines) | read in BACKLOG 17c | make the needed headers public, or move the code into the library |
| D8 | no hand-written outliner is left; `OutlineSupport::legacy` and `OutlineProvider::legacy()` have no built-in user; legacy string presets stay in the folding consumer | `blocks.hpp`, the folding consumer | read in B3's capture | keep `legacy` for a consumer's own provider or remove it with a breaking release; the presets go with B6 |
| D9 | item scratch field on the public type | `StoredItem::touchedBy` in `store.hpp` | read | side table inside `putLayer` ([layer-item plan](layer-item/plan.md) P5) |
| D10 | same file name, two roles: `src/saved-views.mjs` (215 lines, the client) and `tools/saved-views.mjs` (661 lines, a local server) | `src/`, `tools/` | measured | rename by role; check for shared logic |
| D11 | the native block table is read by C++ (`table_reader`), three Wasm decoders and JavaScript | `lib/src/read_native_block_table.cpp`, `wasm/` | read in MODULES section 3 and NATIVE_PROTOCOL | **parity by design**: keep, and keep the parity check; not debt |
| D12 | `view.js` is 1,813 lines in one file | `src/view.js` | measured | split (M3); coordinate with the [one-viewer plan](../sessions/viewer-consolidation.md), which made the shell the only Web viewer and removed the Git browser page (so D10's mention of it is closed) |
| D13 | the order a change's files are applied in (removals, then by growth) is written twice | `app/sub0canvas.cpp`, `lib/src/revision_index.cpp` | read | one library call ([block identity plan](block-identity/plan.md) P5) |
| D14 | the coverage report sits in the block index and has nothing to do with ids | `lib/include/sub0canvas/block_index.hpp`, `lib/src/block_index.cpp` | read | move to the `blocks` module |

## 7. Changing this map

A new block, a merge or a split is edited here first, with its evidence, and recorded in the commit message. A split of the code module itself is a separate change that follows
[../MODULES.md](../MODULES.md) section 2 ("a new DEPENDS is a design change: the commit says why") and, for the findings above, an owner decision.
