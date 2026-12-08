# Modules

Status: in force (2026-11-30). The library is a set of modules, and the build, the tests and the timing gate are arranged by them. This document is the
design: what each module is for, the rules, and when one leaves the repository. **Which files, dependencies, tests and benchmark rows a module has is in
one place, [`cmake/modules.cmake`](../cmake/modules.cmake)**, which the build, the boundary check and the area gate all read. How to run the gates is
[TESTING.md](TESTING.md), "Area gates".

## 1. The modules

In dependency order: a module uses only modules above it.

| module | responsibility | uses |
|---|---|---|
| `protocol` (`protocol/`) | transport-independent records and frames | nothing |
| `support` | private helpers: lines, JSON writing and reading, the one hash | simdjson |
| `envelope` | the request and response envelope every command protocol shares (Sub0Fabric contract section 7); private | `support` |
| `blocks` | finding the blocks of a file, behind the language provider seam, and the region markers laid over them | `support` |
| `source` | header-only: the document source seam and its in-memory implementation | nothing |
| `layers` | layer data (an item and its places) and its JSON | `support` |
| `folding` | fold regions, the folded views, read requests and their answers | `blocks`, `support`, `source`, `layers` |
| `view_definition` | fold-grade interval sets, ordered stacks, portable selection evaluation and effective comparisons | `folding`, `support` |
| `replies` | edits, skeletons, the revisioned canvas, turn control: what a model writes | `folding`, `blocks` |
| `log` | the event envelope, the log seam (amendment A18) and the acknowledgement frontier | `support` |
| `store` | the state folded from events, inboxes and durable activity projections | `log`, `layers` |
| `catalog` | the saved-view catalog: publications, access, references and changes ([VIEWS.md](VIEWS.md) section 9) | `store`, `content`, `support` |
| `identity` | block identity over revisions (`BlockIndex`), diff hunks, content ids | `blocks` |
| `document` | the layers as a document: the snapshot writer, the diagnostic parser, layers rendered for a model | `identity`, `layers`, `store`, `replies` |
| `git` | parsing git's output | `source`, `support` |
| `table_reader` | reading the native block table | `protocol` |
| `history` | the per-scope revision index, and writing the block tables | `identity`, `git`, `table_reader` |
| `query` | the `query-1` protocol over a document and a store | `document`, `envelope`, `store` |
| `review` | anchors, the resolver, claims, views and sessions | `identity`, `layers`, `log`, `store`, `history`, `git`, `replies`, `folding` |
| `commands` | the `review-1` protocol over a store ([AGENT_REVIEW.md](AGENT_REVIEW.md)) | `envelope`, `store`, `layers`, `identity`, `review` |

`app/` (the I/O: `sub0canvas_io`) sits above all of them. `sub0canvas::sub0canvas`, what a consumer links, is every module together, so a consumer does
not choose; one that wants a part links `sub0canvas::<module>`.

Two placements follow from the rules rather than from the names. `claims` sits in `review`, not with the store, because a claim follows its block
through renames and merges and so reads the block index's events. `table_reader` is apart from `history` so that a reader of a table, the Wasm one
included, compiles and links no index.

`doc_layers.hpp` still includes everything that moved out of it (`block_index.hpp`, `layer.hpp`), so code that included it for the whole set is
unchanged.

## 2. The rules, and what enforces each

| rule | enforced by |
|---|---|
| Every file under `lib/src` and `lib/include` is in exactly one module | `check_modules` (quick tier) |
| A module includes only its own headers and those of what it declares; a public header includes no private one | `check_modules` |
| A module's objects need no symbol outside what it declares, also behind a forward declaration | the build: one `sub0canvas_closure_<module>` program each, linked with the whole module and nothing undeclared |
| Dependencies have no cycle | a module is declared after what it depends on; both readers of the list refuse otherwise |
| A library test links its module alone, plus the module's declared `TEST_DEPENDS` | the build |
| Every test has an area, and every benchmark row belongs to exactly one module | `check_modules`, `check_bench_areas` (quick tier) |

All of it runs in the build and the quick tier, so the pre-push gate and the hosted smoke run hold every rule. Each check was seen to fail on a
deliberately broken tree when it was written (2026-11-30); the first version of the unlisted-file rule passed on a broken tree, which is why a check
over nothing is now an error.

`TEST_DEPENDS` is for cases that check behaviour across a boundary (a store snapshot inside a layered document, a `Canvas` as a second document
source). It widens what a test may use and nothing the module itself may use: the closure program guards that.

**Changing the shape.** A new file goes into a module in the change that adds it. A new `DEPENDS` is a design change: the commit says why, and a
dependency that would point upwards means the code is in the wrong module or a seam is missing. A new module gets a row above, its tests and its
benchmark rows. `app/` still includes private headers of `lib/src` (BACKLOG item 17c).

## 3. Outside the library

* **Git reads in `app/`**: `sub0canvas.cpp`'s `readBlobs` and `GitSource::read` each write a request file and parse `git cat-file --batch`. The first
  also checks sizes before it asks for bodies. One reader with a size limit is enough.
* **The shell command runner**: Sub0Platform has an argument-vector runner (BACKLOG item 17d).
* **JavaScript** has no modules the build enforces. `src/model.js` is the one reader of the document format, shared by the viewer and the tools. The
  three `wasm/` decoders answer the same `count` and `window` interface. `src/extensions.js` validates [viewer extension data](EXTENSIONS.md) and resolves
  page, panel and view identities. It compiles `view-spec-1` field selectors and projects bounded rows. `src/view.js` owns route state, the retained DOM,
  dock placement and the renderer registry. Extension pages and panels reuse the same renderers. `src/graph.js` owns bounded compound layout from links.
* **Browser timing** (`tools/k0/env.mjs` for power and quietness, `tools/platform-id.mjs`): general measurement code with nothing of the Canvas format
  in the machine probes or the platform naming rule.

* The `content` module owns the existing Git-compatible content ID implementation. Store link receipts and the block/index path both use it
  directly. The store can hash its semantic fields without loading a block index or language provider.

## 4. When a module leaves this repository

The test is the one that started Sub0Fabric ([DECISIONS.md](DECISIONS.md) section 5): **a second consumer of the same mechanics**. Until then a target
gives the isolation without the cost of versions, pins and releases.

| candidate | now | moves when |
|---|---|---|
| `blocks` with `replies` (about 2,000 lines) | Sub0Squad's main use of the library (its sources reach `outline`, `canvas` and `edits` far more than `doc_layers`) | no move planned: it came here from Sub0Squad and is this product |
| `protocol` with `table_reader` | self-contained | a second repository needs the frames |
| The git-ref log store (built in `app/`) | behind the store contract suite | Sub0Fabric W6, as planned |
| Process and file mechanics | use Sub0Platform's | already there |
| Browser timing probes and the platform naming rule | stay | a second repository times pages, or names baselines on a public repository: then Sub0Perf |
| `log` | stays: the core never links Sub0Fabric, which proves the envelope as a record shape in its own tests (DECISIONS section 5) | |
| `store`, `identity` and everything above them | stay | |

The blocks module privately links the C tree-sitter runtime and its Python, CMake, C and C++ grammars. Their build and [MIT notices](../treesitter/NOTICES.md) live under `treesitter/`.
