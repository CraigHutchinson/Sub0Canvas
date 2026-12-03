# Backlog

Status: living. One ordered list of what is left; an item that is done leaves the list (`git log` is the record of the work done; [RESUME.md](RESUME.md) says what exists). Each item names its slice
([BACKBONE.md](BACKBONE.md) section 10, [AUTHORING.md](AUTHORING.md) section 7, [BLOCK_DISCOVERY.md](BLOCK_DISCOVERY.md) section 5, [CHANGE_VIEWS.md](CHANGE_VIEWS.md) section 8) and the requirements it must meet are in
[REQUIREMENTS.md](REQUIREMENTS.md). Why each choice was made: [DECISIONS.md](DECISIONS.md).

```
 next milestone: the Canvas backbone, its viewer the backbone of the portal view (item 1: F1 ─▶ F5; with the squad's migration, item 2)
 now: folding (M3 onward)                                        phase 2: agent review rest first      phase 3: history and scale        phase 4: widening
 gate and test audit (parallel)                                  V1a page ─▶ V1 comments ─▶ V2         S2 ─▶ P0 ─▶ P1, P2                V3-V5, G2-G5, P3-P5
 Fabric W3 ─▶ W4 ─▶ W5, W6 ─▶ W7  (other repositories)           inbox and sync = acceptance round     S3 real repositories, S4 shards   D2, D3, E1, C1
 mock-squad and views leftovers (parallel)                       D1 conformance corpus
```

Phase 2 is sequential (each slice is used before the next is built). The rest of phase 1 runs in parallel.

## The edit path and claims: wrong writes found by reading (2026-12-03), first

Found by reading the code at `ca0308c`; none has been reproduced, so each starts with its test seen failing. These change what gets written or who may write, so they
come **before** the folding steps below.

Brief: [sessions/wrong-writes-and-fold-coherence.md](sessions/wrong-writes-and-fold-coherence.md).

| order | fault | test |
|---|---|---|
| E1 | A line at column 0 starting `=== END`, `=== READ:`, `=== FILE:` or `=== EDIT:` inside a `FILE` body ends the body: the file is written cut short, and an `=== EDIT:` line there edits another file. A `<<<<<<< SEARCH` line anywhere in a `FILE` body turns it into search edits (`canvas.cpp` `parseCanvasReply`). `applyEdits`, `splitSnippets` and `parseReadRequests` find the markers mid-line too. This repository's own docs and reply fixtures hold such lines. Written verbatim, or the reply refused: the choice needs a framing rule (a decision record) | `file-block-holding-protocol-lines-written-verbatim` |
| E2 | `EDIT ... SYMBOL run` replaces the **first** function whose leaf name is `run`, even when another is named exactly `run`, and never says the name fits two (`canvas.cpp`, the `replaceSymbol` resolve). Exact match first; two without one are refused | `symbol-edit-prefers-exact-and-refuses-ambiguous` |
| E3 | `LINES 5 - 7` or an en dash replaces line 5 only, leaving 6 and 7 (`std::atoi`, which is also undefined on overflow). A spec not read whole is refused | `lines-spec-en-dash-or-spaced-refused` |
| E4 | Region claims know nesting only by dotted name, while regions nest by line range: two writers can hold an outer and an inner region and both write the inner one. Block claims and region claims never block each other | `nested-undotted-regions-claims-exclusive`, `block-and-region-claims-conflict` |
| E5 | A whole-file write ignores the base revision and silently overwrites later commits (the raw API; `Session` refuses it) | `whole-file-stale-base-refused` |
| E6 | `applyEdits` sorts line edits unstably: `LINES 5` with `AFTER 5` depends on the standard library, and `AFTER` gets no overlap check | `edits-same-line-after-and-lines-deterministic` |
| E7 | Block merges that form a cycle retire both blocks' claims, and a split cycle branches about 2^32 times during replay (`claims.cpp` `resolveInto`; the second part inferred) | `carry-cycle-resolves-bounded` |
| E8 | Smaller: `Session::stage` numbers against pending edits even after a read with the overlay off (`stage-after-overlay-off-read-refused`); a whole-file revert does not conflict with a stale insert at either end (`revert-conflicts-with-stale-edge-insert`) | as named |

**Cost, to measure in the performance milestone:** the streaming guard recounts the file's lines for every SEARCH line on every network piece (`turn_control.cpp`;
bench `bench-stream-guard-large-file`); `applyReply`, `applyWithinClaims` and the squad copy the whole canvas history on each reply, so long sessions slow down.

**In Sub0Squad**, to go with its move to one target tree: `canvas_agent.cpp` and `fork.cpp` resolve `READ SYMBOL` their own way (a region name opens nothing; an ambiguous
name opens the first); and its shared page finds regions without a language outline while the claim check reads the same page through the braces fallback, so a page
can be offered a region its commit then refuses (inferred).

**Not yet reviewed:** `joinContinuation`, `completeCutFile` and `endsInsideBlock`; the outline providers in depth; store and event replay; the review commands; the
Wasm and Python bindings; `GitSource` used from several threads (its const `read` changes a cache: inferred race).

## Robust outlining: Python first (2026-12-03)

Options, scores and measurements: [BLOCK_DISCOVERY.md](BLOCK_DISCOVERY.md) section 7. **L0 first, whatever is chosen:** with CRLF endings a blank line ends a Python
block (about 29% of functions in the measured corpus), so a `SYMBOL` edit leaves the old tail behind; and a `SYMBOL` matching no block is appended as a duplicate.
Then slices L1 to L8 of 7.7, or the tree-sitter route. An optional `treesitter-python@1` with recovery for half-written files is built, tested here and off for consumers (7.10).
**Making it the default and removing `indent@3`**, as one change: give `partial` one meaning (folding and claims read it as unbalanced markers); give the provider
`indent@3`'s leading fold targets; make it a module the blocks registry returns for Python, in place of the three direct `indentProvider()` calls in
`outline.cpp`; accept the span changes of 7.10 in identity records; check Sub0Squad's build, which would then fetch and compile the C sources. Then delete
`indent@3` (`check_one_account`). C++ through tree-sitter and incremental reparsing are unmeasured.

## Folding, a core feature to make solid; a no-lost-commit check (needed now); volatile regions (later) (owner, 2026-12-02)

* **Folding is a core feature to make solid** (owner, 2026-12-02): one model of targets (any block or range), detail levels, a default policy, expand and
  detail requests, a deterministic budget and annotations; design in [FOLDING.md](FOLDING.md), requirements R-FOLD-1..14, slices F0-F7 (its section 9).
  M3 and F2 are built; M4, F3 and O1 only in part. **Before F4: steps C1 to C8 of [FOLDING.md](FOLDING.md) section 14** (coherence pass of 2026-12-03, with its edge
  cases and test names). First the rest of **C1**: an unnamed target is addressed by its range, inline methods by their container, and ambiguous candidates printed so they can be
  told apart. Then **C2**, the
  second number-column stripper in `edits.cpp`, which can remove real text from a SEARCH block. Also open: the tests named in sections 9 and 13.3 that do not exist,
  stale R-FOLD reasons in [REQUIREMENTS.md](REQUIREMENTS.md), FOLDING.md sections 9, 11.1, 12 and 13.1 brought into line with 13.3, and the `OutlineProvider`
  signature break listed or undone.
  Then F4 (budget, error-focus policy), the presets removed once Sub0Squad has moved, O2 and F5-F8. The syntax comparison (F7) is a Sub0Squad dogfood job.
* **One surface, the project as a flattened view** (owner, 2026-12-02, "now or later"): folder and file as fold targets, runs of untouched files as one line,
  path-qualified addresses with per-file line numbers, file summaries ([FOLDING.md](FOLDING.md) section 11, R-FOLD-15..21). Recommended later, as slice F8 after
  F4; what F0 to F3 must keep so it stays additive is its 11.8 (R-FOLD-21).
* **Folding reads through one source seam, and other layers fold and show inline** (owner, 2026-12-02): `DocumentSource` reused as the seam (moved to a
  header-only `source` module, an in-memory and a file-system implementation added); any layer folds with the same levels; hybrid views write an active layer's
  records (compile errors first) below their lines, counted on fold lines, stale ones never placed ([FOLDING.md](FOLDING.md) section 13, R-FOLD-22..28;
  slices M2 and M4 amended, O1 after F3, O2 after F4).
* **A no-lost-commit check over a canvas's transaction log** (that plan's K4): every committed line is in the tip or was replaced by a later commit that touched
  it; a seeded overwrite is reported naming the commit. Beside `applyWithinClaims`.
* **Volatile regions:** temporary, not written into the text, anchored to a line range (also inside a function), claimable like a marker region and gone with the
  run. For taking existing code and delegating areas of it, or splitting responsibility within a block. Not supported now; `anchor.hpp` is the likely base.
  Not needed until work starts from existing code. In the folding model a volatile region is an anchored store record, the same shape as an annotation
  ([FOLDING.md](FOLDING.md) 4.6, slice F6, R-FOLD-14).

**Direction (owner, 2026-12-02):** one view for one file or many, and a clean ship: a slice that brings a better mechanism removes what it replaces
([FOLDING.md](FOLDING.md) section 11).

## Ordered list

1. **The next milestone is the Canvas backbone, which includes the Canvas viewer as the backbone of the portal view** (owner, 2026-12-01). The milestone is
   wider than this item: the squad's move onto the canvas is its [backbone plan](https://github.com/CraigHutchinson/Sub0Squad/blob/main/docs/sessions/canvas-backbone-adoption.md) (item 2). This item is the viewer part, the front door ([brief](sessions/canvas-front-door.md), which
   holds the work items FD1a to FD13 and E7; the [design across repositories](https://github.com/CraigHutchinson/Sub0Squad/blob/main/docs/sessions/canvas-front-door.md)).
   The viewer becomes a shell that a consumer extends with data and serves through a provider: following a chosen worker, layer views (the task graph among
   them), link health, then commands. First: F1, following a worker, proved here on a fixture with no consumer. Forward only. **Deep links for sharing context
   (FD13) stay open**, reprioritised behind the shell. Nothing is built; the design's eight owner decisions are answered (2026-12-02), so F1 may start. **Before F1 writes much data** (owner, 2026-12-02): capture every step and model call by default, and give recorded data a lifetime so scopes can be cleaned up ([brief](sessions/capture-and-lifetime.md): CL1 and CL2 first). **Owner (2026-12-02): keep it lean; the canvas store comes before other work; add post-run archiving** (CL5; the order is CL1, CL2, CL3, CL5). Of the items below it draws on 6
   (Fabric W4 and W7), 7 (V1a's page work, in part pulled forward) and 20 (E7).
2. **The squad's adoption, what is owed** (its [canvas-backbone-adoption brief](https://github.com/CraigHutchinson/Sub0Squad/blob/main/docs/sessions/canvas-backbone-adoption.md); keep the two in step). Sub0Squad follows `main`. Owner-run or needing a real model: a real attempt with
   compiler diagnostics at several places, re-captured to replace `fixtures/golden` (R-U1-4); the short T0 comparison (`half-written`, `undeclared-member`); [MOCK_SQUAD.md](MOCK_SQUAD.md) section 7 is the feed-back list.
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
5. **Views and sessions, the limits** ([VIEWS.md](VIEWS.md) section 8): the quick ones as tests or `SessionPolicy` data, one at a time; the ones that need design (a per-scope change index, a canvas undo, paging inside a form) after. The channel (R-PIN-8, with Fabric W4), presence
   and peer patches (R-PIN-13) stay planned; the seams are in place.
6. **Sub0Fabric** (its own repository; F0 is lifted and CI is green): W2's rest (the read-only Sub0Log codec adapter, the budgets as benchmarks), **W3** the `query-1` protocol and the projection shared with `layeredJson`, with transport-independent contract tests;
   **W4** the transports: the `IHttpFront` / `IHttpClient` seam, implementation A (Sub0Squad's HTTP/1.1 lifted onto Platform `net`, plus SSE), implementation B (Boost.Beast), the HTTP/2 route ([DECISIONS.md](DECISIONS.md) section 9); Canvas itself stays free of I/O (R-BB-7);
   **W5** Sub0Squad's journal onto Fabric behind an option off by default (frames against lines: `lines` is the journal-1 file unchanged, `frames` is checksummed), the work overview reading through the merged reader, a deep link from a portal row to its canvas view;
   **W6** Canvas events on Fabric, the git-ref store (lifted from the one built in `app/`) and the git-notes and SQLite proofs of concept beside the directory store (one store contract suite for all); **W7** the viewer shell integration (view definitions as data, work items as items, the optional Node viewer from the shared projection). Item 1 draws on W4 (the provider's transport) and W7 (the home of the shell's contracts, settled before FD5).
7. **V1a, the live views** (item 1's FD1a and FD1b take its page's mounting and keyed patches first; [AUTHORING.md](AUTHORING.md) section 3.1; K0 shows 8 of 10 interactions breach their budget on 1,590 files): the `serve` process and its transports over the built query layer; the page's JS windowing and keyed patches (the file tree on demand, file content
   on demand, the block list in its chosen shape, scoped and windowed), until `node tools/k0/run.mjs` reports PASS and its baseline is re-recorded; a store-side index so a selective layer filter costs its matches; a text backing from git. The [Wasm outline experiment](NATIVE_PROTOCOL.md#webassembly-viewer-proving-ground) proved native/Wasm reader parity and stays opt-in after the browser comparison. Then **V1 comments** (comment, reply and resolve from the page, over the review command handler) and the rest of **V2**; acceptance is a real review round on this repository's docs, recorded as a scenario (the scenario runner of [AUTHORING.md](AUTHORING.md) section 6 is part of it).
   **First, and alongside V1a: the rest of the [agent review work](sessions/agent-review/README.md)** ([AGENT_REVIEW.md](AGENT_REVIEW.md); `sub0canvas review` is built): block ids in command-line anchors and a real round on this repository, `FileLog` on the shared codec, the review cost metrics, and the round across two clones.
8. **V0 completion** ([sessions/v0-worktree-snapshot.md](sessions/v0-worktree-snapshot.md)): finish Markdown blocks (Setext and nested section scopes) and render them in the viewer, the worktree's uncommitted state as a last turn, merge commits titled by the change they merge.
9. **Block discovery D1, D2** ([BLOCK_DISCOVERY.md](BLOCK_DISCOVERY.md) 2.1 lists the open D0 faults): the conformance corpus per language with hand-checked outlines; data formats (YAML, JSON, XML, Markdown); the policy that skips unnamed nodes; `index.outliners` in the snapshot, one reviewed batch
   with the format change.
10. **S1's last 120 bytes and S2** ([SCALE.md](SCALE.md) 6.3): 319 B per block against the 200 B target (an expected failure in `perf/metrics.json`): the event log behind a cursor, the public `Block`'s id and signature strings; the merge pass over live blocks; sketches and per-path checkpoints; the per-user
    cache shared across clones (A19); expiry of retired blocks; `layeredJson` and the query `events` page are a few percent slower since the id width grew. **S0's rest** ([sessions/s0-scale-harness.md](sessions/s0-scale-harness.md)): 10^7 and streamed 10^9 lines, profile B in the benchmarks, change sets with known lineage, the index's identities against the truth.
    B1's rest: compact the item itself (interned writers, sources and layers; an out-of-line transition; ~200 B needs a columnar layout), extension-state checkpoints for the B2/B3 reducers, a lamport-keyed tail for a merged multi-writer log.
11. **G1's rest and P0-P2**: scale the [local Git browse session and libgit2 comparison](GIT_SOURCE.md) to wider repositories and complete the persistent CLI control; the truth on real histories (S3: sibling projects and the Linux kernel; the owner approves each download); persisted checkpoints (needs a `BlockIndex` reader, distinct from the [binary live block table](BACKBONE.md#git-replay-and-frontends)); a stopping revision on `history`; branch-to-main `carry` with `mergeBase`. Then **P0** changes from local git
    (footprints at block level, hunk fingerprints, stacks; S0's change sets as truth), **P1, P2** overlap, conflict and lineage (carved-from, supersedes, integrates, depends-on, ports; spike coverage), checked also on the owner's private reference topic, numbers only. First the change-view gaps the mirror
    exposes ([CHANGE_VIEWS.md](CHANGE_VIEWS.md) section 10: reverted state, stale stacks, evil merges, file footprints, guards, column units, case-only paths, regenerated files).
    <a id="desktop-viewers"></a>
    **Desktop viewers** (parallel with Web V1a). The native Qt and Python viewers use the pinned Git browse API. Qualify additional platforms,
    run the comparative walk and follow the [desktop brief](sessions/desktop-viewers.md). Backlog syntax highlighting through a language-extensible token provider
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
    [requirement](sessions/canvas-source-addressing.md#clone-a-viewpoint-at-a-pinned-revision)); V3-V5 (edits and suggestions, checks and push, a second actor); D3 tree-sitter (languages chosen by S3's numbers); S3 large public repositories, S3-private (the budgets on the measured work-dominated monorepo, numbers only); S4 the sharded
    store; G2-G5 (GitHub items, issues and project items, events and subscriptions, write-back); P3-P5 (change views in the authoring tool, forge and tracker sources, topic inboxes and carve-out proposals); M1, a live sandbox for the mirror (parked: a local forge, a forge-CLI stand-in, or a live test repository
    through `github --execute`, [MIRROR.md](MIRROR.md)); E1 an editor served by the same `serve`; C1 collaborative review; a SARIF export of the issues layer (R-EXP-1); the policy registry and loader (BACKBONE.md 14.4) when the first policy needs a second arm.
16. **One unbounded extraction and its anonymised mirror (low priority)** ([sessions/scale-extraction.md](sessions/scale-extraction.md)): a month of one active area of the private monorepo with its pull requests, comments and reviews, as the scale stress for the history and the viewer (a block's commits, the changed sub-ranges, compacted unchanged turns, a scope that reaches back in time); a seeded anonymiser that keeps the organisation of the work and replaces its content with placeholder text, so a representative mirror can be stored. S3-private's measurement, numbers only. Adapters design: [ADAPTERS.md](ADAPTERS.md).
17. **Consolidation, from the 2026-11-30 review** (each its own change, in this order):
    a. The tools' JavaScript git runners clear the inherited `GIT_*` variables for the child, as `app::runGit` does and `tools/agent-smoke` does for its own.
    c. `browse` answers in the shared envelope that `query-1` and `review-1` use (a DECISIONS row), and `app/` stops including the private `lib/src` headers.
    d. The process runner moves to Sub0Platform's argv-based one (standard input by pipe, standard error kept), which removes the shell-character refusal.
    e. Retire `cmake/platform_msvc.cmake`: raise the Sub0Platform issue (item 3 names the `strerror` half), bump the pin, delete the adapter.
    f. The tests of `app/` leave the requirement-test loop in `CMakeLists.txt`.
    g. Design documents' opening status paragraphs shrink to one word and a date; their built-lists duplicate RESUME (BACKBONE section 2 included).
18. **Modules, what is left** ([MODULES.md](MODULES.md); the targets, boundary checks and area gates are built; each step its own change): (a) one batch blob
    reader in `app/`, before 17d; (b) public headers that still include more of the library than they use, found by reading them against their module's
    `DEPENDS`; (c) raise in Sub0Perf a way to give its gate the rows it must measure, then decide the push-time area timing ([DECISIONS.md](DECISIONS.md) section 9).
19. **macOS** (desired, postponed by the owner 2026-11-30; v0.5.0 was tagged without it): port Sub0Platform's POSIX sources, which are Linux-only, replace `std::views::enumerate` where Apple's libc++ lacks it, then turn the hosted
    leg on with a runner label that is still served. What failed is in [TESTING.md](TESTING.md#legs-outside-the-full-tier).
20. **The Sub0 substrate and reuse** ([review, 2026-11-30](reviews/2026-11-30-fabric-substrate.md); [DECISIONS.md](DECISIONS.md) section 11): the shared contracts are
    **settled** in Sub0Fabric ([CONTRACTS.md](https://github.com/CraigHutchinson/Sub0Fabric/blob/main/docs/CONTRACTS.md)), and its [adoption plan](https://github.com/CraigHutchinson/Sub0Fabric/blob/main/docs/BACKLOG.md) names every package and its owner. Sub0Canvas's are the agent review
    packages (item 7), and after them: `events` over the store paged by frontier, so a late event shifts no page (E7, its A6); and `app/` on Sub0Fabric's store, with a
    one-time converter, retiring `FileLog` (A7). The first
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
    without a polling script, and item 22's remote transcript can use the same feed. Related command-line work still open: `inbox`, `reply`, `state` and `serve`
    ([AUTHORING.md](AUTHORING.md) section 3), `events` paged by frontier (item 20), and the persistent CLI control (item 11).
    `review inbox --wait` ([AGENT_REVIEW.md](AGENT_REVIEW.md) section 2) polls once a second and sees only the local refs; fetching is open.
