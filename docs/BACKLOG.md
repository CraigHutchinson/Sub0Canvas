# Backlog

Status: living. One ordered list of what is left; an item that is done leaves the list (`git log` is the record of the work done; [RESUME.md](RESUME.md) says
what exists, [FEATURES.md](FEATURES.md#end-state) where it leads). Start at **Next phase**. Everything after it is held work, each item in one place; numbers
there are stable citations. Why each choice was made: [DECISIONS.md](DECISIONS.md).

## Next phase

In order. Each makes the project view the one way a project is seen (the [end state](FEATURES.md#end-state)).

| # | why | change | proven by | needs |
|---|---|---|---|---|
| N1 | A maximum a reader cannot rely on is not a budget, and bytes are not the reader's tokens | A consumer's cost function in `FoldSpec` (pure; bytes by default); overlay rows and notices charged; one search that folds files, then folders, then overlays until the view fits | no view over a property sweep of budgets, overlays and a non-linear cost exceeds its maximum unless it says nothing can; same input, same bytes | none |
| N2 | The caller has to rank files itself (`FoldSpec::nearest`) | The library ranks from the focus: the focused blocks, their file, the files it includes or imports, its folder, then tree distance; `nearest` overrides | sandbox expected text for a focus in a deep folder | none |
| N3 | Expansions are lost between calls, so an agent asks again | A view record holds its requests as anchors (path, target, level) and replays them through `foldProject`; fork copies them | a restarted process gives the same bytes; an anchor follows a rename or reports `moved` | N1 |
| N4 | Two sets of file writers: the MCP server splices, claims and resolves symbols in Python beside the C++ canvas ([DECISIONS.md](DECISIONS.md) section 13) | The server asks the executable to plan and publish an edit (`document_editor.cpp`'s path) and to claim; the Python copies go | the MCP tests pass with the Python resolver, splicer and claim file removed; one claim is seen by both | [write tooling](sessions/write-tooling.md) slice 1 |
| N5 | Three string views repeat the fold planner, one with its own size estimate | Remove `foldedViewFor`, `sectionViewFor` and `regionView`; a READ of a path answers from `foldView` | `check_one_account` names them as removed; the consumer builds | Sub0Squad moves to `foldProject` first |
| N6 | Work cannot be handed out inside a file that has no marker regions | Volatile regions and scratch blocks as anchored records that fold and are claimed as marker regions are ([F6](sessions/folding/06-volatile-regions.md), [F7](sessions/folding/07-scratch-blocks.md)) | two writers in one function body; an edit outside a claim is refused | N3 |
| N7 | The band is library only, so a terminal or MCP agent cannot ask for it | `sub0canvas fold DIR --floor BYTES --nearest PATH`, and `canvas_fold` passes them | sandbox expected text; the MCP fold test | N1 |
| N8 | The sandbox records wrong answers an agent reads today | A wrapped import's tail keeps its opening line; scope-closing lines join the fold above; a `= default` destructor is named | the expected files under `fixtures/sandbox/` change to the right text | none |
| N9 | Several parts of the library were not reviewed closely on 2026-12-23 ([ledger](sessions/canvas-review-2026-12-23.md#not-reviewed)) | Review them as that ledger lists, each finding weighed and verified first | a ledger with every finding's outcome | none |

## Open review findings

Every finding a review left open, in one place; a fixed one leaves this list. Fix the ones that need no decision before the next release.

| finding | source | next |
|---|---|---|
| Sub0Squad has two copies of `leaf()` | review of 2026-12-04 | during adoption (item 2), use the provider's local names and the shared outline kind predicates |
| A 100-deep containment chain draws a 3468 x 6200 px graph: the budget bounds nodes, not pixels | [view review](reviews/2026-12-05-view-specs-and-graph.md) 3; [views](clean/views-and-extensions/plan.md) P3 | **owner decision**: a cap in `view-spec-1`, or the author's choice |
| One item identity has two names (`id`, `key`) across projections; five writers repeat the item's members | [layer item plan](clean/layer-item/plan.md) P1, P2 | **owner decision** on the name, then consolidate |
| The no-lost-commit check cannot be written as worded for whole-text revisions (`replaceText`, `revertTo`, SEARCH edits): the log says they touched every line, so a stale overwrite passes | [no-lost-commit check](#smaller-each-its-own-change) | **owner decision**: require the shown revision on every whole-text write (refuses the overwrite at its source), or report a whole-text revision that removes another author's lines |
| The store accepts any `detailFormat` | [layer item plan](clean/layer-item/plan.md) P9 | **owner decision**: refuse, or declare the value open |

Decisions the owner holds; the folding work packages are in [sessions/folding/](sessions/folding/README.md).

## Known issues of captured blocks

One task per piece of work. Each block's `README.md` says what goes wrong for its user, and its plan holds the detail and the test to see failing first. Tasks
already in the findings table above (graph pixel bound, item identity name, `detailFormat`) are not repeated.

| task | plan | needs |
|---|---|---|
| Grow the requirement trace with each capture, and move it to a shared library | [brief](sessions/requirement-trace.md) | none |
| Choose how far ids agree across replays, and what may revive or move one | [identity modes](sessions/identity-modes.md); [block identity](clean/block-identity/plan.md) P1, P10 | a dedicated review |
| Compare bodies without any language's comments | [block identity](clean/block-identity/plan.md) P6 | parked as a documented gap (owner, 2026-12-09): needs a contract by which a provider tells the index where its comments are |
| Save and load a block index | [block identity](clean/block-identity/plan.md) P2 | a format decision |
| Reach the memory aim and bound what only grows | [block identity](clean/block-identity/plan.md) P3, P4 | a public `Block` change; capture and lifetime CL3 |
| Prove the outliners: a conformance corpus per language, then linearity | [block discovery](clean/block-discovery/plan.md) P1, P3 | parked as documented gaps (owner, 2026-12-09) |
| A budget for outlining, then caching and reading in pieces | [block discovery](clean/block-discovery/plan.md) P8, P9 | a stated budget |
| Item numbers: check them or state the duty | [layer item](clean/layer-item/plan.md) P10 | **owner decision** |
| Offer removing a refused source at once; bound what the page keeps | [provider seam](clean/provider-seam/plan.md) P1, P2 | a consumer that needs removal; a stated limit |
| Report a lost edit as unknown | [provider seam](clean/provider-seam/plan.md) P5 | what the server can say of a request made in another session |
| A view root: the project, a folder or a file anchors a view definition | [views](clean/views-and-extensions/plan.md) P11 | the viewer's root (proof of concept built) |
| Manifest validity across versions; the contract's home | [views](clean/views-and-extensions/plan.md) P10, P8 | **owner decision**; Fabric W7 |
| Names by block, region languages, standard paths for data and Markdown; more languages and a grammar's own injections | [block discovery](clean/block-discovery/plan.md) P5, P7, P10; P6, P11 | a naming and a snapshot-format decision; a use for the language |
| Take the store's bookkeeping out of the public item; check the projections' member lists | [layer item](clean/layer-item/plan.md) P5, P7 | P7 follows the item name decision |
| Extension scripts; commands, link health and cross-document anchors in views | [views](clean/views-and-extensions/plan.md) P6, P7 | **owner decision**; the front door's FD6, FD9, FD11 |

## Backbone performance acceptance

The three passes the owner required are done and accepted (2026-12-09; [SCALE.md](SCALE.md) sections 6.5 to 6.8). Held for a later round:

Left, each with its measurement:

| target | measured | why it waits |
|---|---|---|
| an edit, past four rounds | 10.8 ms against 3.3 ms (3.3 times a reference without the reads) | the rest is git processes for the reads and the ref; fewer needs a git process left running for refs, or writing in process |
| parse a changed file from its last tree | parsing is 78% of a replay | block ids must not depend on what was parsed before ([DECISIONS.md](DECISIONS.md) section 9) |
| one projection for fold targets and blocks | the second walk is about 90 ms of 1.17 s over this repository | changes every provider's interface for about 8% |
| the doc-comment check of every declaration (S73, `withDocComments`) | the warm fold view of 1k lines went from 0.735 ms to 0.86 ms (+17%) and a cold outline by 4% in C++, 19% in JavaScript and none in Python; measured against the commit before S73 on 2026-12-09; the cost stays linear (4 times the declarations, 4 times the time) | the comment can be found without a sibling lookup per declaration, by noting comments as the walk meets them; that needs the same answer on every grammar and a test of each |
| edit by SEARCH, edit by lines | 4.5 and 1.6 times a copy of the file (2 and 0.7 us) | had their rounds |
| a `fold` that names a `view` and a `path` | would save re-sending at most 256 KiB over loopback | a second fold request shape in the viewer, provider and protocol |
| time the viewer (K0) and compare its JSON, native and Wasm forms | not measured | needs a host with a browser to drive |

The timing run of 2026-12-09 after the rounds (`ctest --preset timing`, twice, quiet machine) failed on eight rows against the baseline recorded that morning,
and the baseline's `accepted` log now holds each with its reason. One is real: the warm fold view, +18%, from S73 (the row above). The other seven are the
git-process rows (+17% to +44%): `ctest` gives every run the Windows line-ending git configuration (`test/ctest.gitconfig`, added after the baseline was
recorded), which slows git and its hand-written references alike (an edit: +38% against +32% for its reference); a direct run without it matched the old values (1.31
against 1.30 ms), and with `GIT_CONFIG_GLOBAL` set to that file it measured 1.87 ms. K0 (browser timings) was skipped by its own test: no host with a browser to drive.

A further round measures against a reference, takes a viable finding (1.5 times its reference, or a twentieth of a journey) through three rounds, and keeps a change at break even only with a named benefit.

## Approximate block and text discovery

Start with opt-in similarity suggestions for read-only `find` and block lookup. Preserve exact IDs, qualified names and literal hits at the top, then
offer ranked candidates for misspellings, casing or separator differences, and incomplete names. Show why an item matched and keep ambiguous candidates
visible. Measure simple identifier and text similarity before deciding whether semantic retrieval improves searches where the query and source use
different vocabulary. Use cases include `readRote` finding `readRoute` and a query for “reverse itinerary” finding the relevant function despite
different naming.

The proposed extension point is a **search provider** for candidate retrieval, with a **matcher** for deterministic scoring inside discovery.
This keeps lookup distinct from the outliner, which discovers block structure, and the anchor resolver, which locates an existing reference.
At the first receiving slice, review a common read-only search request carrying the pinned revision, document or path scope, query and result budget.
Return stable block IDs or revision-bound text ranges, match method and ranking evidence. Revalidate candidate identities and visibility at that cut.
A semantic provider can own its embedding model, model version and index, including invalidation when source or model changes. Prove local similarity first.
An unavailable provider leaves ordinary discovery usable.

Use the existing seams as groundwork. `RevisionIndex::named` and `symbolTargets` supply exact symbol candidates. The viewer's `findBlocks`
is a read-only history lookup. Compare the anchor resolver's bounded trigram scoring for reuse if a receiving case warrants extraction. Preserve existing
exact lookup and ambiguity behavior. Introduce the API with a real discovery caller and fixture, so the provider contract can be checked against both
identifier suggestions and scoped text search. [Shared source addresses](sessions/canvas-source-addressing.md) and [write tooling](sessions/write-tooling.md)
own exact edit targeting. A suggestion must be resolved and revalidated as a separate exact edit target before it can authorize a write.

Acceptance covers exact precedence, near misses, ambiguous names, unrelated queries, scope and revision isolation, and stale or unavailable provider
results. Compare retrieval quality and cold and warm latency on the same corpus, with candidate and byte budgets. Keep embedding and index work off the
exact lookup path and defer it until similarity results show where it would help.

## The viewer and its server: what is left

The Canvas shell is the one Web viewer ([VIEWER.md](VIEWER.md)) and one `sub0canvas serve` answers browsing, folding, events, commands, presence and saved
views ([QUERY.md](QUERY.md#the-server-and-its-sessions)). The shell's own list is the [front-door brief](sessions/canvas-front-door.md). The server's, each its
own piece of work, none waiting for the owner unless it says so:

* Presence and commands speak for the server's one `--as` actor. Several actors on one server need a transport that authenticates each (Fabric W4).
* `serve --workers` answers requests beside a slow one, but requests of one lane still queue (a `GitSource` is for one thread at a time). The lab's view
  evaluation and the snapshot are still a process per request.
* `sub0canvas review` opens the log itself rather than forwarding to a running server; the log's lock keeps the two consistent.
* The library's session layer (`session.hpp`, `view.hpp`: pinned views with pending edits, quotas, `view.put@1`) is not hosted.
* Commands create, delete and rename no file; no host offers a `spend` command (the squad's, parked).
* A comment cannot be anchored on uncommitted lines. `comment-survives-edit` is a C++ test, not a scenario file.
* **The raw canvas view** ([VIEWER.md](VIEWER.md#canvas-or-raw)): left: a declaration row opens to full only; a document with no folding source (a static bundle) shows plain file text, not the agent's view.
* The worktree view runs `git status` on each request and follows an uncommitted rename only when the bytes are the same.
* The lab's change feed is woken only by publications made through the same lab server.
* The idempotency clause (`requestId`, digest, `replayed`) and the contracts `session-1`, `canvas-event-provider-1` and `saved-view-1` are owed to Sub0Fabric.
* `/outline` stays while the [Wasm delivery comparison](NATIVE_PROTOCOL.md) is open; its only clients are `wasm/browser.mjs` and its test.
* **Not measured** (owner's machine only): first paint and per-action p95 on the private monorepo, CLI and libgit2 arms (item 11). Each browse operation
  took about 250 ms there and opening a file is two.

## The terminal and viewer division

[DECISIONS.md](DECISIONS.md#14-the-terminal-is-the-product) says which layer owns what. Where the code does not yet follow it:

* **The viewer reshapes a file's rows** (`compactBlankRows`, `combineSignatureRows` in `src/fold-model.js`), so a reader sees lines the text does not have
  that way. Decide for each whether the renderer should print it, which saves an agent's tokens, or the viewer should drop it.
* **A single file is folded from text the page sends**, and the server reads the view's own copy for a root. Fold the file over the view too.
* **The folding lab keeps a reader's action history in JavaScript** (`compactFoldRequests`, `foldBackActions`): move what is folding behaviour into the
  tool, or retire it with the lab.
* **A view with no budget is not bounded.** `foldProject` reads at most 512 files and says what it left; no limit covers the bytes answered.
* **The viewer cannot show the command for a root view** (`foldTerminalCommand` covers one file and names the lab's fixtures), and a working-tree root view
  is not folded again when a file changes on disk.
* **A submodule is left out of its parent's fold without a word, and an ignored folder answers "nothing to fold"** without saying why.
* **`--fold` addresses are paths from the repository's top**, also when the command runs in a folder below it.

## Folding test sandbox

The wrong answers the sandbox holds are N8. **Other tests still read this repository's sources** (`test/snapshot.test.js` over `lib/src`, `test/git-outline.test.js` over `app`): move them to the
sandbox or another fixture.

## History, commits and pull requests in the viewer (owner, 2026-12-08)

Not started. A design first, over [ADAPTERS.md](ADAPTERS.md): a file is shown first and its history and pull requests arrive after, per file and on demand; entry
from open pull requests as well as from the tree; this repository as the dogfood source; `serve` answers one request a lane, so a slow forge request must not hold
quick ones; a forge login is the owner's to approve.

## Held items

1. **The Canvas backbone's viewer, the front door of the portal view** (owner, 2026-12-01). The shell, its providers and the server are built
   ([VIEWER.md](VIEWER.md), [QUERY.md](QUERY.md)). Left: the [front-door brief](sessions/canvas-front-door.md), windowing and K0 first, and
   [the server's list](#the-viewer-and-its-server-what-is-left). **Before a producer writes much data** (owner, 2026-12-02): capture every step and model call
   by default and give recorded data a lifetime ([brief](sessions/capture-and-lifetime.md)). **Keep it lean; the canvas store comes before other work**
   (owner, 2026-12-02). It draws on item 6 (Fabric W4 and W7) and item 7 (V1a's page work).
2. **Parked (owner, 2026-12-07) until the major Sub0Canvas work is in place. The squad's adoption, what is owed** (its [canvas-backbone-adoption brief](https://github.com/CraigHutchinson/Sub0Squad/blob/main/docs/sessions/canvas-backbone-adoption.md); track both plans). Without a model: the squad still copies the whole canvas history on each reply, where `CanvasTrial` tries and rewinds. On the squad's side, needing a real model: the short T0 comparison
   (`half-written`, `undeclared-member`); [MOCK_SQUAD.md](MOCK_SQUAD.md) section 7 is the feed-back list.
   Done means: a real attempt's `layers/` opens in the viewer with *Trace across turns* following an issue by `id`, and README's table of fields beyond the basics says which fields the producer writes.
   Open on the squad side: its portal reading the `orchestration` layer, per-section write claims in the fork executor (B3); here, the viewer's F1.
3. **The gate and the test audit** ([TESTING.md](TESTING.md), "What a push waits for"): measure the runtime of each ctest test and benchmark row on a quiet machine (`ctest --preset quick --output-junit`, one quick `auto --report-only`); add the
   `test_gate_rows` tier test. The [viewer coverage table](TESTING.md#viewer-performance-and-receiving-tests) records the small query rows, bounded live-view requests and receiving checks.
   Sub0Perf checks deterministic metrics for the [small index, replay, revive and binary codec rows](TESTING.md#small-and-large-backend-rows).
   The Windows host's [timing baseline covers 65 of 69 rows](TESTING.md#baseline-coverage-2026-11-30). Raise per-row tiers, corpus caching, the confirmation cap and parallel rows
   in Sub0Perf. Move the heavy rows to the full tier when Sub0Perf supports the tier declaration.
   Still unjudged: three unsteady rows, to be made steady and then added, and `query setup`, which times an empty call and needs its row fixed or dropped. Re-accept the earlier rows that now measure far faster than recorded. File the Sub0Platform issue for the `strerror` clang failure.
   The [C++ coverage audit](TESTING.md#c-coverage-audit-2026-11-28) records the current findings. Settle the receiving checks at their slices using the [follow-up brief](sessions/cpp-coverage-follow-up.md).
4. **Mock-squad leftovers** ([MOCK_SQUAD.md](MOCK_SQUAD.md) section 4.1): a pinned actor's reads show the pin; an `advance` that lands edits through the loop; views with claims; fork; atomic land over two base revisions; `advance` with a moved held block; the inbox half of B2.
   Regenerate `fixtures/mock` only for an intended byte change, with an "identical modulo" check.
5. **Views and sessions, the limits** ([VIEWS.md](VIEWS.md) section 8): what is left needs design (a per-scope change index, a canvas undo, paging inside a form). The channel (R-PIN-8, with Fabric W4)
   and peer patches stay planned; the seams are in place.
6. **Sub0Fabric** (its own repository; F0 is lifted and CI is green): W2's rest (the read-only Sub0Log codec adapter, the budgets as benchmarks), **W3** the `query-1` protocol and the projection shared with `layeredJson`, with transport-independent contract tests;
   **W4** the transports: the `IHttpFront` / `IHttpClient` seam, implementation A (Sub0Squad's HTTP/1.1 lifted onto Platform `net`, plus SSE), implementation B (Boost.Beast), the HTTP/2 route ([DECISIONS.md](DECISIONS.md) section 9); Canvas itself stays free of I/O (R-BB-7);
   **W5** Sub0Squad's journal onto Fabric behind an option off by default (frames against lines: `lines` is the journal-1 file unchanged, `frames` is checksummed), the work overview reading through the merged reader, a deep link from a portal row to its canvas view;
   **W6** Canvas events on Fabric, the git-ref store (lifted from the one built in `app/`) and the git-notes and SQLite proofs of concept beside the directory store (one store contract suite for all); **W7** the viewer shell integration (view definitions as data, work items as items, the optional Node viewer from the shared projection). Item 1 draws on W4 (the provider's transport) and W7 (the home of the shell's contracts, settled before FD5).
7. **V1a, the live views** (the mounting and keyed pane patches landed with item 1; [AUTHORING.md](AUTHORING.md) section 3.1; K0 shows 8 of 10 interactions breach their budget on 1,590 files): the page's windowing and event-scoped updates (the block list in its chosen shape, scoped and windowed), until `node tools/k0/run.mjs` reports PASS and its baseline is re-recorded; a store-side index so a selective layer filter costs its matches; a text backing from git. The [Wasm outline experiment](NATIVE_PROTOCOL.md#webassembly-viewer-proving-ground) proved native/Wasm reader parity and stays opt-in after the browser comparison. Then **V1 comments** (comment, reply and resolve from the page, over the review command handler) and the rest of **V2**; acceptance is a real review round on this repository's docs, recorded as a scenario (the scenario runner of [AUTHORING.md](AUTHORING.md) section 6 is part of it).
   **First, and alongside V1a: the rest of the [agent review work](sessions/agent-review/README.md)** ([AGENT_REVIEW.md](AGENT_REVIEW.md); `sub0canvas review` is built): the round across two clones (with the owner).
8. **V0 completion** ([sessions/v0-worktree-snapshot.md](sessions/v0-worktree-snapshot.md)): a hand-checked Markdown corpus and a screenshot of the docs in the viewer. Markdown renders on request, sections as blocks.
10. **S1's last 120 bytes and S2** ([SCALE.md](SCALE.md) 6.3): 319 B per block against the 200 B target (an expected failure in `perf/metrics.json`): the event log behind a cursor, the public `Block`'s id and signature strings; the merge pass over live blocks; sketches and per-path checkpoints; the per-user
    cache shared across clones (A19); expiry of retired blocks; `layeredJson` and the query `events` page are a few percent slower since the id width grew. **S0's rest** ([sessions/s0-scale-harness.md](sessions/s0-scale-harness.md)): 10^7 and streamed 10^9 lines, profile B in the benchmarks, change sets with known lineage, the index's identities against the truth.
    B1's rest: compact the item itself (interned writers, sources and layers; an out-of-line transition; ~200 B needs a columnar layout), extension-state checkpoints for the B2/B3 reducers, a lamport-keyed tail for a merged multi-writer log.
11. **G1's rest and P0-P2**: scale the [local Git browse session and libgit2 comparison](GIT_SOURCE.md) to wider repositories (with the private monorepo's CLI and libgit2 arms) and complete the persistent CLI control; the truth on real histories (S3: sibling projects and the Linux kernel; the owner approves each download); persisted checkpoints (needs a `BlockIndex` reader, distinct from the [binary live block table](BACKBONE.md#git-replay-and-frontends)); a stopping revision on `history`; branch-to-main `carry` with `mergeBase`. Then **P0** changes from local git
    (footprints at block level, hunk fingerprints, stacks; S0's change sets as truth), **P1, P2** overlap, conflict and lineage (carved-from, supersedes, integrates, depends-on, ports; spike coverage), checked also on the owner's private reference topic, numbers only. First the change-view gaps the mirror
    exposes ([CHANGE_VIEWS.md](CHANGE_VIEWS.md) section 10: reverted state, stale stacks, evil merges, file footprints, guards, column units, case-only paths, regenerated files).
    <a id="desktop-viewers"></a>
    **Desktop viewers** (parallel with Web V1a). The native Qt and Python viewers use the pinned Git browse API and keep the typed C++ browse API. Qualify additional platforms,
    run the comparative walk against the Canvas shell, and follow the [desktop brief](sessions/desktop-viewers.md). Backlog syntax highlighting through a language-extensible token provider
    with an initial C++, Python and Markdown pilot. Preserve readable plain text and measure highlighting on large files. Review theme contrast, scaling, keyboard focus,
    long paths and block names, and splitter behavior across the viewers using the same visual fixtures.
12. **B2, B3, B4 on the consumer side**: Sub0Squad's verdict through the store (the A/B over recorded replies, 0 changed bytes, R-BB-5's squad half), per-writer cursors when writers merge, a stable item order across layer moves; Sub0Squad's fork executor taking write claims per section; name anchors, the production
    edit protocol that binds an `editable` result to its base revision, SARIF and GitHub range conversion (G2), real Sub0Squad diagnostics as the anchor corpus ([sessions/canvas-source-addressing.md](sessions/canvas-source-addressing.md)), a block-level content hash beside the context pair.
13. **C++23 adoption, the rest**: a `std::ranges` pass over the gated hot files (store, query, claims, view, session, resolver, inbox, `BlockIndex`), only with an interleaved A/B per file on a quiet machine, keeping only what the gate shows is not slower; the raw index loops that remain (mostly in those files);
    `std::to_string` chains of three or more integer parts (never `std::to_string(double)`: it is `%f` and `std::format` prints the shortest form; `views::enumerate`'s index is `ptrdiff_t`, a `-Wsign-compare` error against `size_t`, so leave such loops; views can defeat vectorisation); the owner's picks of `std::expected` conversions ([DECISIONS.md](DECISIONS.md) section 9).
14. **Any time, no library change**: Sub0Squad measures the issues layer where it acts (off against adaptive on bugs-10 and other clipped cases, 10 runs per arm; inline detail against the summary alone); runtime evidence from Sub0Squad on canvas ([sessions/canvas-runtime-evidence.md](sessions/canvas-runtime-evidence.md));
    Sub0Platform finishes moving the C++ layer out of Sub0Squad so `app/` and `serve` adopt it ([sessions/platform-migration.md](sessions/platform-migration.md)).
15. **Phase 4, widening** (ordered after phase 2's acceptance round, by what the owner's use showed): test coverage and assertion evidence ([sessions/canvas-test-coverage.md](sessions/canvas-test-coverage.md)); revision-bound prose verification ([sessions/canvas-prose-verification.md](sessions/canvas-prose-verification.md),
    [issue #3](https://github.com/CraigHutchinson/Sub0Canvas/issues/3)); shared source addressing ([issue #2](https://github.com/CraigHutchinson/Sub0Canvas/issues/2)); revision-pinned viewpoint clones ([issue #1](https://github.com/CraigHutchinson/Sub0Canvas/issues/1),
    [requirement](sessions/canvas-source-addressing.md#clone-a-viewpoint-at-a-pinned-revision)); V3-V5 (edits and suggestions, checks and push, a second actor); S3 large public repositories, S3-private (the budgets on the measured work-dominated monorepo, numbers only); S4 the sharded
    store; G2-G5 (GitHub items, issues and project items, events and subscriptions, write-back); P3-P5 (change views in the authoring tool, forge and tracker sources, topic inboxes and carve-out proposals); M1, a live sandbox for the mirror (parked: a local forge, a forge-CLI stand-in, or a live test repository
    through `github --execute`, [MIRROR.md](MIRROR.md)); E1 an editor served by the same `serve`; C1 collaborative review; a SARIF export of the issues layer (R-EXP-1); the policy registry and loader (BACKBONE.md 14.4) when the first policy needs a second arm.
16. **One unbounded extraction and its anonymised mirror (low priority)** ([sessions/scale-extraction.md](sessions/scale-extraction.md)): a month of one active area of the private monorepo with its pull requests, comments and reviews, as the scale stress for the history and the viewer (a block's commits, the changed sub-ranges, compacted unchanged turns, a scope that reaches back in time); a seeded anonymiser that keeps the organisation of the work and replaces its content with placeholder text, so a representative mirror can be stored. S3-private's measurement, numbers only. Adapters design: [ADAPTERS.md](ADAPTERS.md).
18. **Modules, what is left** ([MODULES.md](MODULES.md); the targets, boundary checks and area gates are built): raise in Sub0Perf a way to give its gate the rows it must measure, then decide the push-time area timing ([DECISIONS.md](DECISIONS.md) section 9).
19. **macOS** (desired, postponed by the owner 2026-11-30; v0.5.0 was tagged without it): port Sub0Platform's POSIX sources, which are Linux-only, replace `std::views::enumerate` where Apple's libc++ lacks it, then turn the hosted
    leg on with a runner label that is still served. What failed is in [TESTING.md](TESTING.md#legs-outside-the-full-tier).
20. **The Sub0 substrate and reuse** ([review, 2026-11-30](reviews/2026-11-30-fabric-substrate.md); [DECISIONS.md](DECISIONS.md) section 11): the shared contracts are
    **settled** in Sub0Fabric ([CONTRACTS.md](https://github.com/CraigHutchinson/Sub0Fabric/blob/main/docs/CONTRACTS.md)), and its [adoption plan](https://github.com/CraigHutchinson/Sub0Fabric/blob/main/docs/BACKLOG.md) names every package and its owner. Sub0Canvas's are the agent review
    packages (item 7). The store query part of E7 (Fabric A6) uses frontiers and rejects stale page tokens. The live and archive changes providers already consume it (E7).
    Measure frontier request and receipt sizes as the number of writers grows in FD2. Moving `app/` onto Sub0Fabric's store with a one-time converter and retiring
    `FileLog` (A7) also remain open. The first
    thing to do before Canvas links Fabric is elsewhere: one Sub0Platform tag pinned across the family (P1).
21. **Later: extension script with isolation, and agentic self-extension** (owner, 2026-12-02). For development convenience the squad's own extension may run script in the shell
    for now; every other extension stays data. Later: provision isolation and security so third-party and user extensions can run script (what each may read and call, and no reach
    to the command token). Ideally the squad's workflow can then extend itself: an agent writes an extension or tool, which runs under the same isolation. Design first; no third-party
    or user script, and nothing agent-written, runs before it.
22. **Later: remote monitoring over a single-user channel** (owner, 2026-12-02, to consider). Reach the viewer from the owner's other device over Tailscale or a Cloudflare
    tunnel limited to that one user; compare the two in a design first. Wanted with it: a **transcript of the work the squad has done**, readable remotely, and **considered controls
    for answering the inbox** (and for any other command) from there. The design must settle: who is authenticated and how the command token stays safe; which commands are allowed
    remotely, with what confirmation (spending, off-machine and cancel among them); a record of every remote answer and command; what the transcript leaves out (secrets, hidden
    tags, a person's live position, which is never sent to a remote viewer). Until then the viewer and its commands stay on loopback. Installing or signing in to either service
    is the owner's step.
23. **A waiting inbox for agents** (owner, 2026-12-02: agent tooling that reports a consumer's progress at a low rate; after item 12). An agent follows a consumer's run
    without a polling script, and item 22's remote transcript can use the same feed. Related command-line work still open: `inbox`, `reply` and `state`
    ([AUTHORING.md](AUTHORING.md) section 3), `events` paged by frontier (item 20), and the persistent CLI control (item 11).
    `review inbox --wait` ([AGENT_REVIEW.md](AGENT_REVIEW.md) section 2) polls once a second and sees only the local refs; fetching is open.
24. **Generate the third-party license registry** ([brief](sessions/dependency-license-registry.md)). Use the dependencies resolved by CMake to generate
    the registry, release notices and SPDX SBOM from one inventory. Prove the approach on the Tree-sitter grammars and optional viewers, then gate
    missing or changed license evidence in CI. Reuse that inventory for the Tree-sitter notices once it reproduces the existing attributions.
25. **Safe Canvas writes and Unix-style tooling** ([Astra-reviewed brief](sessions/write-tooling.md)). Start with virtual draft files that materialize through
    create-if-absent, directional insertion with explicit newline policy, and last-put reads. Then prove guarded continuation seams and ordered batches with
    typed references and transactional publication. Define a narrow Unix-style CLI and tool subset first, with exact patching and constrained awk/sed later.
    Reuse the edit-bound and scratch-block contracts, and give every tool explicit defaults and repair hints. The [MCP portability brief](sessions/mcp-portability.md)
    covers shared host packages, canonical claims, and the independent cross-runner shootout.
26. **Production-readiness naming review** (owner, 2026-12-06). Consider **Mylar** as a candidate name for Sub0Canvas when the project is ready
    for production consideration. The name decision is open. At that review, assess name availability and the impact on repository links,
    packages, CLI names, and consumers. Any rename depends on the review and an explicit decision.
27. **Parked (owner, 2026-12-11): publish the VS Code extension alpha to Open VSX.** The extension ([vscode-extension/](../vscode-extension/)) packages and installs locally and its icon and banner are in; the publish waits on the
    `craighutchinson` namespace claim, tracked in [EclipseFdn/open-vsx.org#17109](https://github.com/EclipseFdn/open-vsx.org/issues/17109). Resume with [PUBLISH_OPENVSX.md](../vscode-extension/PUBLISH_OPENVSX.md) once the namespace is granted.

## Smaller, each its own change

* **The project view, the rest of F8** ([FOLDING.md](FOLDING.md) 11, [workspace brief](sessions/folding/08-workspace-surface.md), R-FOLD-34 to 37): a root in a
  view definition; a run expanded by address, in the tool first; a per-declaration level control; saying when the 64-setting cap drops a reader's oldest level;
  file summaries (11.7); workspace composition as one selection for flat text and tree; copy and reference appends through that projection
  ([VIEWS.md](VIEWS.md#appending-a-saved-selection-across-files)); finer summary candidates, pinned floors and reuse across expansions
  ([summary levels](sessions/folding/09-summary-levels.md)). The R-FOLD rows still naming tests that do not exist get them ([work packages](sessions/folding/README.md)).
* **A budget in the model's tokens** (owner, 2026-12-22): after N1's cost function, establish which vendors publish a usable tokenizer, its licence and cost, and
  whether an estimate with a measured margin is enough. The library stays free of any one tokenizer.
* **A no-lost-commit check** over a canvas's transaction log (every committed line is at the tip or was replaced by a later commit that touched it), beside
  `applyWithinClaims`; see the owner decision above on whole-text writes.
* **Structural edit bounds in the project view:** F8 excludes folder, file and run rows from edit ranges ([FOLDING.md](FOLDING.md) 15, R-FOLD-29 and 30).
* **libgit2 for the working tree and review streams** ([measurements](GIT_SOURCE.md#both-backends-stay-2026-12-08)), with a fallback and status parity tests.
* **`src/view.js`** is over 2,000 lines; split it by pane ([block map](clean/BLOCK_MAP.md) D12).
* **Not checked:** the README's prerequisites on clean Linux and Windows machines. No CMake code checks the GCC 14 floor
  ([issue #143](https://github.com/CraigHutchinson/Sub0Canvas/issues/143) holds the documentation passes, MCP and VS Code findings).
* **Needs another repository:** Sub0Perf taking the rows its gate must measure (18), `FileLog`'s batch append in Sub0Fabric's contract, and a Sub0Platform
  release holding the process runner ([DECISIONS.md](DECISIONS.md) section 9).
