# Module boundaries

A review of 2026-11-30: which parts of this repository can stand alone, what holds the others back, and where each could live. The work it leads to is
[BACKLOG.md](BACKLOG.md) item 18. Which libraries the family uses is [DECISIONS.md](DECISIONS.md) sections 5 and 7.

## 1. What the build enforces today

The library is one static target, `sub0canvas`, so any source file may use any other and nothing fails when a boundary is crossed. Only `protocol/`
(`sub0canvas_protocol`), `app/` (`sub0canvas_io`) and the desktop viewer are targets of their own.

## 2. What links alone

Method: the object files of one group, an empty `main` and simdjson, linked with GCC 16.2 on Windows. A missing symbol is a real dependency. This says
nothing about headers, which are listed separately.

| group | sources (`lib/src`, with `scan.hpp` and `json_util.hpp` as used) | links alone | held back by |
|---|---|---|---|
| Block discovery | `blocks` | yes | |
| Replies and folding | `blocks`, `outline`, `edits`, `canvas`, `turn_control` | yes; `test_edits`, `test_replies`, `test_turn_control` and `test_canvas_model` pass against these alone | `test_outline` has one case that uses `BlockIndex` |
| Event envelope | `event` | yes | |
| Binary block-table reader | `read_native_block_table`, `protocol/frame.cpp` | yes | headers: `block_table.hpp` includes `revision_index.hpp` for the writer, so a reader compiles against the index headers |
| Git output parsing | `git_plumbing` (header: `source.hpp`) | yes | |
| Store and inboxes | `event`, `store`, `inbox` | no | one function, `projection::confidenceName`, defined in `doc_layers.cpp`; headers: `Anchor`, `Link` and `LayerItem` live in `doc_layers.hpp` |
| Block identity | `blocks`, `hunks`, `content_id`, `doc_layers` | no | `Store::snapshotJson` (the snapshot writer) and `foldRegionsFor` (layer rendering) |

`claims` needs `BlockIndex`'s event log because a claim follows its block through renames and merges, so it belongs above identity, not with the store.
`revision_index`, `anchor`, `resolver`, `query`, `view` and `session` are the product's core and are coupled by what they do; nothing here argues for
splitting them.

**`doc_layers` is the one knot.** Its header and its 1,400-line source hold five things: block identity (`Block`, `BlockIndex`, `TextSource`,
`EventLog`), layer data (`Anchor`, `Link`, `LayerItem`, `LayerMeta`), the compiler and test diagnostic parser (`parseIssues`), the rendering of layers
for a model (`layerSummary` to `parseIssueReads`) and the snapshot writer (`layeredJson`). It includes `store.hpp`, which includes it back through
`doc_layers.hpp`.

## 3. Outside the library

* **Git reads in `app/`**: `sub0canvas.cpp`'s `readBlobs` and `GitSource::read` each write a request file and parse `git cat-file --batch`. The first
  also checks sizes before it asks for bodies. One reader with a size limit is enough.
* **`app/` and the private headers** (`json_util.hpp`, `scan.hpp`, `projection.hpp`): BACKLOG item 17c.
* **The shell command runner**: Sub0Platform has an argument-vector runner; BACKLOG item 17d.
* **JavaScript**: `src/model.js` is the one reader of the document format, shared by the viewer and the tools, and already stands alone. The three
  `wasm/` decoders answer the same `count` and `window` interface. `src/view.js` is one closure over shared page state; where to cut it follows from the
  panel contract of the viewer shell (issue 5), so cutting it first would be guesswork.
* **Browser timing** (`tools/k0/env.mjs` for power and quietness, `tools/platform-id.mjs`): general measurement code with nothing of the
  Canvas format in the machine probes or the platform naming rule.

## 4. Where each could live

The test for a repository of its own is the one that started Sub0Fabric ([DECISIONS.md](DECISIONS.md) section 5): **a second consumer of the same
mechanics**. Before that, a CMake target gives the isolation without the cost of versions, pins and releases.

| candidate | now | moves when |
|---|---|---|
| Replies and folding with block discovery (about 2,000 lines) | a target of its own: Sub0Squad's main use of the library (its sources reach `outline`, `canvas` and `edits` far more than `doc_layers`) | no move planned: it came here from Sub0Squad and is this product |
| `protocol/` | already a target; with the reader of section 2 it is self-contained | a second repository needs the frames |
| Git-ref log store (being built in `app/`) | behind the store contract suite | Sub0Fabric W6, as planned |
| Process and file mechanics | use Sub0Platform's | already there |
| Browser timing probes and the platform naming rule | stay | a second repository times pages, or names baselines on a public repository: then Sub0Perf |
| Event envelope | stays: the core never links Sub0Fabric, which proves the envelope as a record shape in its own tests (DECISIONS section 5) | |
| Store, inboxes, claims, identity, views, sessions | stay | |

## 5. Order of work

Each step is its own change. No step changes behaviour or output bytes: golden bytes, deterministic metrics and the timing gate decide that. The public
header `doc_layers.hpp` keeps including whatever moves out of it, so a consumer changes nothing.

1. **Targets for what already links alone**: block discovery, replies, and the block-table reader, with `sub0canvas::sub0canvas` still linking them all.
   Their tests link only their own target, so the build guards each boundary. `test_outline`'s `BlockIndex` case moves to `test_block_index`.
2. **Layer data in its own header and source** (`Anchor`, `Link`, `LayerItem`, `LayerMeta`, `confidenceName`): the store and inboxes then link without
   identity.
3. **The snapshot writer and the layer rendering out of `doc_layers.cpp`**: identity then needs neither the store nor folding. The diagnostic parser
   moves with them.
4. **The block-table row types in a header without the index**, so a reader includes only the protocol and the rows.
5. **One batch blob reader in `app/`**, before item 17d changes how it starts a process.

Step 1 is the cheapest and protects the part another repository depends on. Steps 2 and 3 are worth most to maintenance and carry the most risk of a
slower gated path, since they move code between translation units.
