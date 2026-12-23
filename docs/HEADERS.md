# Public headers: the map

Status: living. Every header in `lib/include/sub0canvas/` (47), grouped by what it is for. Each line is taken from the
header (its opening comment where it has one); the header is the contract, this page only routes to it. The four entry points a consumer
meets first are in [README.md](../README.md), "The C++ library".

## Blocks, folding and names

| header | what it is |
|---|---|
| `blocks.hpp` | block discovery behind one seam: every language's provider turns a text into the same `Outline`; `Languages` chooses the provider |
| `reply_forms.hpp` | the reply forms a model is taught (SEARCH/REPLACE, SYMBOL, FILE, FILE UNTIL), for consumers' prompts; each is tested against the parser |
| `outline.hpp` | folded views of source files (`foldView`, levels and overlays; the older `foldRegions`, `foldedView`, `sectionView`), READ requests and answers |
| `fold_budget.hpp` | fitting a fold to a byte budget: demand, reduction, policy and the audit of what was reduced |
| `markers.hpp` | region markers in a file's own comments (`#region` and its forms), laid over its outline |
| `names.hpp` | what a file declares and where it writes a name, read from the syntax tree on each call |
| `cmake_syntax.hpp` | a syntactic CPM call in a CMake file (`CpmDeclaration`), for the CMake provider |
| `block_index.hpp` | stable block identity: ids assigned at first appearance and carried through edits by reconciliation |
| `hunks.hpp` | which lines of a block a commit changed: `git diff -U0` hunks mapped into the block's old and new spans |
| `anchor.hpp` | source anchors: a text-quote selector bound to its revision, found again after the source changed |
| `source_anchor.hpp` | durable source addresses and their JSON interchange (`SourceAnchor` as a producer observed it) |
| `resolver.hpp` | the source-anchor resolver: maps an anchor made at one revision onto a document at another |

## The canvas, replies and edits

| header | what it is |
|---|---|
| `canvas.hpp` | the revisioned canvas: files at revisions, transactions, conflict detection, the revision log, the reply parser |
| `canvas_source.hpp` | a live canvas as a document source, at its tip or at pinned revisions |
| `canvas_events.hpp` | a canvas as events (`canvas.edit@1`): rebuild the canvas, its history and every pin from the log and a `BodyStore` |
| `edits.hpp` | search/replace and line edits applied to a set of files (`applyEdits`), with tolerant matching |
| `skeleton.hpp` | a declared structure completed into a file that compiles: the model declares, the harness completes |
| `turn_control.hpp` | pure rules over a reply's text while it streams: cancel and re-prompt early, continue a cut-off reply |
| `doc_layers.hpp` | the layered document: layers and items bound to stable block identities, the issues layer, the `layered-doc-1` writer |
| `layer.hpp` | layer data: an item of any layer and the places it belongs (a block id, or a path and line) |
| `layer_cut.hpp` | the layers one store contributes, as JSON, under the visibility of the whole document |
| `visibility.hpp` | what a reader may be shown: hidden-tag items and every event that would name them |
| `link_policy.hpp` | store link policy: the fields selected at write time and at the read cut, link health and issues |

## The store, events and claims

| header | what it is |
|---|---|
| `event.hpp` | the event envelope (`{kind@ver, writer, lamport, subject, time, payload}`) and the log seam |
| `store.hpp` | the store core: items with a source, state, tags, links and open data, held as the fold of an event log |
| `frontier.hpp` | `frontier-1`: what a reader has seen, as the highest lamport value per writer |
| `inbox.hpp` | subscriptions delivered as inboxes: a standing query with a cursor that moves only on acknowledgement |
| `claims.hpp` | claims and notes: a time-limited lease on an item, a block or a file, held by a writer, all as events |
| `activity.hpp` | durable focus records (`activity.touch@1`); presence is the separate, ephemeral view |
| `body_store.hpp` | where the large payloads of events live: each stored once, named by its content id |
| `content_id.hpp` | the content id of a text: its git blob id, so an id computed here equals the one git holds |
| `scope_removal.hpp` | planning the removal of a scope's segments, and the record that says it happened |

## Views, sessions and the viewer

| header | what it is |
|---|---|
| `view.hpp` | pinned and unpinned views: an observer of one document at a position, refresh as a delta in four forms |
| `session.hpp` | sessions and the workspace that contains them: the only holder of views, pending edits and subscriptions |
| `presence.hpp` | where others are looking now: what each session last said, kept for at most 30 seconds, never an event |
| `view_catalog.hpp` | the catalog of saved views and models: immutable definition revisions, a published head per stable id |
| `view_definition.hpp` | saved-view definitions as data: pinned mounts, spans, set operations and stack layers |
| `command_gate.hpp` | what stands between a request to change something and its doing: class, confirmation, idempotence, rate limit |

## Sources, history and tables

| header | what it is |
|---|---|
| `source.hpp` | document sources: where a revisioned document comes from, in the four questions a source answers |
| `memory_source.hpp` | texts held in memory as a document source with one revision |
| `git_plumbing.hpp` | pure parsers of git's plumbing output; the library never runs git |
| `revision_index.hpp` | the revision-aware index: block identity across a project's history, answered per scope |
| `block_row.hpp` | the row both block tables hand out; a reader needs this and no block index |
| `block_table.hpp` | the binary projection of live blocks from a scoped Git replay, as a read model |
| `native_block_table.hpp` | the same-architecture live block projection for native consumers: the writer |
| `native_block_reader.hpp` | reading that projection: the frame protocol and the row type, no block index |

## Protocols

| header | what it is |
|---|---|
| `query.hpp` | the pure query layer (`query-1`): a JSON request in, a JSON response out, over files at revisions, a `BlockIndex` and a `Store` |
| `review_commands.hpp` | `review-1`: the commands an agent or a person takes part in a review round with, pure over a `Store` |
