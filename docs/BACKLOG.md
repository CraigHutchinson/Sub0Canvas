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

## Edit-path performance and review follow-ups

The remaining folding and outlining work is one package, in order: [sessions/folding/](sessions/folding/README.md).

**Cost, to measure in the performance milestone:** the streaming guard recounts the file's lines for every SEARCH line on every network piece (`turn_control.cpp`;
bench `bench-stream-guard-large-file`); `applyReply`, `applyWithinClaims` and the squad copy the whole canvas history on each reply, so long sessions slow down.

**Not yet reviewed:** `joinContinuation`, `completeCutFile` and `endsInsideBlock`; the outline providers in depth; store and event replay; the review commands; the
Wasm and Python bindings; `GitSource` used from several threads (its const `read` changes a cache: inferred race).

**Consumer rung, to check:** `test_consumer_mock_squad` (`CMakeLists.txt`) passes `CPM_Sub0Platform_SOURCE=${Sub0Platform_SOURCE_DIR}`. Configured by
hand in a fresh directory with that value (the `cpp` subdirectory) the mock squad has no `Sub0Platform::sub0platform` target; the checkout's root works.
Not yet run through ctest's full tier to see whether that path fails the same way.

**Consumer follow-up from the 2026-12-04 review:** Sub0Squad has two copies of `leaf()`. During adoption, use the Canvas provider's local names
and the shared outline kind predicates where the consumer handles the same Canvas nodes.

## Backbone review, 2026-12-06

Reviewed the recent Canvas rollout from `24c708a` through `2c3d2c5`. The review focused on fold results, exact viewer links, scoped anchor placement,
link health, and provider identity. Two failures were reproduced on `2c3d2c5`. The 11 focused test groups passed, including the deterministic Sub0Perf gate. The two reproductions exercise cases outside those assertions.

* **P2 — Fold level can describe the view before the final budget pass.** A one-byte budget, an explicit full expansion of a child and a subsequent refused full-file
  request return a whole-file `line` row. The file's `levelResult.effective` still says `signatures` because budget materialization only updates results
  with the `applied` outcome. Keep the `budgetRefused` outcome and recompute the effective grade from the final view.
  [Folding follow-up](sessions/folding/09-summary-levels.md#review-follow-up-2026-12-06)
* **P2 — Exact links accept duplicate item IDs within one layer.** A local bundle with two `review` items both named `finding` passes model validation.
  Following a shared link for `review#finding` opens the first item. Require a unique match for the layer-and-item key and leave the requested target closed
  when the key is ambiguous. [Front-door follow-up](sessions/canvas-front-door.md#review-follow-up-2026-12-06)

## Robust outlining: one outliner

**Designed and ready to build (owner decisions, 2026-12-07):** [outline coverage, the C/C++ extension table and well-formed qualified names](sessions/outline-coverage-and-names.md) (tasks T1 to T4: `.h` and `.hpp` are C++, every file without a tree-sitter provider is flagged `legacy` or `none` with a gap report, the `braces@5` fallback for unknown extensions goes, the qualified-name defects D1 to D8 are fixed under one conformance table, the heap-per-block row is re-targeted to 332.6 B, and the consumer rung's Sub0Platform source is fixed). Golden fixtures are retired: a future reference fixture is a generator and harness in this repository (AGENTS.md); the next outliner languages follow the [rollout brief](sessions/treesitter-language-rollout.md).

Python and CMake use pinned Tree-sitter providers by default ([DECISIONS.md](DECISIONS.md) 12). The recovery measurements and remaining limits are in
[BLOCK_DISCOVERY.md](BLOCK_DISCOVERY.md) 7.10. **Next (owner, 2026-12-03):** tree-sitter for every language, C++ first, then the
hand-written readers go; the [rollout brief](sessions/treesitter-language-rollout.md). Its engine and C++ steps come before the later folding slices, so those
are built on one reader. C and C++ use the tree-sitter providers by default since 2026-12-07 ([BLOCK_DISCOVERY.md](BLOCK_DISCOVERY.md) 4.5); the
other brace languages are next. Not checked at the switch: layer items attached to the 191 identities this repository's files left unplaced.

**HTML page folding** needs element-level targets for `.html` and `.htm`. The [rollout brief](sessions/treesitter-language-rollout.md#html-page-folding)
owns the markup provider and its viewer checks. D4 owns folding JavaScript, CSS and other supported languages inside the page.

**Declared and used names** (owner, 2026-12-03): list what a block declares, and report where a call of a name occurs, for API audits and integration checks
(R-BLK-13 and 14), on the one engine.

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

Use the existing seams as groundwork. `RevisionIndex::named` and `matchingFoldRegions` supply exact symbol candidates. The viewer's `findBlocks`
is a read-only history lookup. Compare the anchor resolver's bounded trigram scoring for reuse if a receiving case warrants extraction. Preserve existing
exact lookup and ambiguity behavior. Introduce the API with a real discovery caller and fixture, so the provider contract can be checked against both
identifier suggestions and scoped text search. [Shared source addresses](sessions/canvas-source-addressing.md) and [write tooling](sessions/write-tooling.md)
own exact edit targeting. A suggestion must be resolved and revalidated as a separate exact edit target before it can authorize a write.

Acceptance covers exact precedence, near misses, ambiguous names, unrelated queries, scope and revision isolation, and stale or unavailable provider
results. Compare retrieval quality and cold and warm latency on the same corpus, with candidate and byte budgets. Keep embedding and index work off the
exact lookup path and defer it until similarity results show where it would help.

## Folding, a core feature to make solid; a no-lost-commit check (needed now); volatile regions (later) (owner, 2026-12-02)

* **Folding is a core feature to make solid** (owner, 2026-12-02): one model of targets (any block or range), detail levels, a default policy, expand and
  detail requests, a deterministic budget and annotations; design in [FOLDING.md](FOLDING.md) (slices in its section 9), requirements R-FOLD.
  Next are F4's budget picker and focus policy, then the consumer migration from the remaining string presets. O2 and F5–F8 follow. The syntax comparison
  (F7) is a Sub0Squad dogfood job.
* **One surface, the project as a flattened view** (owner, 2026-12-02, "now or later"): folder and file as fold targets, runs of untouched files as one line,
  path-qualified addresses with per-file line numbers, file summaries ([FOLDING.md](FOLDING.md) section 11, R-FOLD-15..21). Recommended later, as slice F8 after
  F4; what F0 to F3 must keep so it stays additive is its 11.8 (R-FOLD-21).
  **Workspace composition:** the headless check proves pinned mounts and CPM dependency links. Use its rows to build one structured selection for flat
  text and the tree. The [F8 workspace brief](sessions/folding/08-workspace-surface.md) owns the receiving view, source bounds and edit routing (R-FOLD-34 to 37).
  Apply the [summary-level review](sessions/folding/09-summary-levels.md) when integrating mixed-grade saved views with the shared planner.
  The [ranked workspace budget](FOLDING.md#45-the-budget-picks-levels-deterministically) keeps recent expansions ahead of background detail and gates a
  1,000-file workload. Next add finer summary candidates and pinned floors, and measure incremental reuse across repeated expansions and changing budgets.
  Route [copy and reference appends](VIEWS.md#appending-a-saved-selection-across-files) through the F8 workspace projection, including overlap, source pins,
  and a shared render budget. Connect historical rebinding to the shared anchor resolver.
  W4/W7 own hosted publication delivery and discovery. [Saved-view contracts](VIEWS.md#9-saved-definitions-composition-and-catalog-review).
* **Folding reads through one source seam, and other layers fold and show inline** (owner, 2026-12-02): `DocumentSource` reused as the seam (moved to a
  header-only `source` module, an in-memory and a file-system implementation added); any layer folds with the same levels; hybrid views write an active layer's
  records (compile errors first) below their lines, counted on fold lines, stale ones never placed ([FOLDING.md](FOLDING.md) section 13, R-FOLD-22..28;
  slices M2 and M4 amended, O1 after F3, O2 after F4).
* **A no-lost-commit check over a canvas's transaction log** (that plan's K4): every committed line is in the tip or was replaced by a later commit that touched
  it; a seeded overwrite is reported naming the commit. Beside `applyWithinClaims`.
* **Volatile regions:** temporary, not written into the text, anchored to a line range (also inside a function), claimable like a marker region and gone with the
  run. For taking existing code and delegating areas of it, or splitting responsibility within a block. Not supported now; `anchor.hpp` is the likely base.
  Not needed until work starts from existing code. In the folding model a volatile region is an anchored store record, the same shape as an annotation
  ([FOLDING.md](FOLDING.md) 4.6, [F6 brief](sessions/folding/06-volatile-regions.md), R-FOLD-14).

* **Scratch blocks** (owner, 2026-12-03): a virtual file or region to write pre-integration work into, with a record of who, what and why that an integrator
  reads in the project view before deciding where it goes ([FOLDING.md](FOLDING.md) 16, R-FOLD-31..33, [brief](sessions/folding/07-scratch-blocks.md)).
* **Structural edit bounds in the project view.** F8 must exclude derived folder, file, and run rows from edit ranges. F6 owns the provisional
  virtual-region rule ([FOLDING.md](FOLDING.md) 15, R-FOLD-29 and 30).

**Direction (owner, 2026-12-02):** one view for one file or many, and a clean ship: a slice that brings a better mechanism removes what it replaces
([FOLDING.md](FOLDING.md) section 11).

## Backbone performance acceptance

After completing the core Canvas backbone backlog, capture this machine's timing baseline from the optimized main build. Record the commit,
toolchain and host profile and run on mains power using Sub0Perf's local lease and calibration. Capture the timing rows in the host baseline and
verify them through the normal Sub0Perf timing gate with the deterministic metrics still enabled. Record any rows without applicable measurements.

Use interleaved before/after runs for optimization decisions. Include primitive edit, fold and wire operations, large-store replay and queries,
and the end-to-end local Git viewer walk from opening a session through folding and reading every folder and file. Include JSON and native/Wasm
measurements along the actual viewer path where both modes apply. Verify that the optimized build preserves results, and record latency, bytes,
allocations and work counters where measured. Withhold milestone sign-off until the resulting baseline and optimization evidence are checked.

## One viewer: the critical path of item 1

The Canvas shell (`index.html`) is the one Web viewer, but it loads only whole documents. Its provider's `document` op returns a full snapshot, and
`/snapshot` took 34 s for six turns of one folder of about 120 files on the private monorepo (467k files). The lazy pinned browse session costs about
250 ms per op there, and it serves only `git-browser.html` and the desktop viewers. `/snapshot` has no server timeout or size cap; the 30 s timeout and
64 MiB cap belong to `/outline`. The steps, their checks and the remove, merge, keep and build lists are in the
[viewer consolidation brief](sessions/viewer-consolidation.md). Each step is one session:

* **Independent, any time:** VC2 server hygiene (dead `provider.command`, one request validator and spawn helper, an `Origin` check on `/browse/session`);
  VC3 the fold sample `vscode-canvas-proof.html` moves to `fixtures/samples/`; the catalog-store decision half of VC9.
* **Critical path, in order:** VC4 one backend contract (browse in `query-1`, an Opus-reviewed DECISIONS row; it absorbs item 17c) -> VC5 browse
  speaks it -> VC6 a lazy document and `createBrowseProvider` in the shell -> VC7 `index.html?repo=&rev=` with folding and the Git walks retargeted
  -> VC8 `git-browser.html` removed, in the same series as VC7.
* **After VC7:** the VC9 shell folding mode (the lab becomes a sample host); VC10 a typed edit bound to its pinned base, with FD6.

* **Copy a block reference (owner, 2026-12-07):** right-click a block in every viewer (the Web shell, Qt and Python) and copy its reference, built from Canvas's confirmed naming semantics (the qualified name and `path#address` grammar, [FOLDING.md](FOLDING.md) 14.4, the exact-link form of [QUERY.md](QUERY.md#shareable-viewer-context-links)), so a pasted reference opens the same block through the shared resolver. Needs the address fixes D1 to D3 of the [outline names brief](sessions/outline-coverage-and-names.md) (Python addresses do not split today; operator names contain the separator) so the copied string round-trips. One shared formatter in the library, not three. Not started.

Item 1's remaining FD work (FD4's durable pins, FD6, FD10) builds on VC6's provider contract, so it follows VC6. V1a's tree and file on demand (item 7)
is VC6 and VC7.

## Ordered list

1. **The next milestone is the Canvas backbone, which includes the Canvas viewer as the backbone of the portal view** (owner, 2026-12-01). The milestone is
   wider than this item: the squad's move onto the canvas is its [backbone plan](https://github.com/CraigHutchinson/Sub0Squad/blob/main/docs/sessions/canvas-backbone-adoption.md) (item 2). This item is the viewer part, the front door ([brief](sessions/canvas-front-door.md), which
   holds the work items FD1a to FD13 and E7; the [design across repositories](https://github.com/CraigHutchinson/Sub0Squad/blob/main/docs/sessions/canvas-front-door.md)).
   The viewer becomes a shell that a consumer extends with data and serves through a provider: following a chosen worker, layer views (the task graph among
   them), link health, then commands. **First: [one viewer](#one-viewer-the-critical-path-of-item-1)** (VC2 to VC10): the shell reads a repository lazily
   and the Git browser page goes; FD4's durable pins, FD6 and FD10 follow VC6. F1, following a worker, is proved here on a fixture with no consumer. Forward only. [Deep links for sharing context](QUERY.md#shareable-viewer-context-links)
   name exact targets and carry verified archive pins. Durable live pins remain open. The mountable shell, keyed pane updates, and the E7/FD12 store query are built. The viewer receives snapshots, completed event cuts and growing text from fixtures. The native archive and live scope providers deliver filtered events and exact source snapshots. The native text feed is served from append-only channels. Captured transcript bodies can be opened from live and archived stores. Reuse integrity verification across pages of an immutable body while keeping authorization per request. Offline replay opens verified source and visible activity. Scoped source publications preserve same-turn versions in live, archived and offline reads. Recorded source receipts resolve older live follow targets directly. The Canvas-only F1a fixture exercises one native two-lane run from a waiting stream to offline replay. A persistent producer writer remains open. Offline replay includes archived bodies from visible saved transcripts. **Before F1 writes much data** (owner, 2026-12-02): capture every step and model call by default, and give recorded data a lifetime so scopes can be cleaned up ([brief](sessions/capture-and-lifetime.md): CL1 and CL2 first). **Owner (2026-12-02): keep it lean; the canvas store comes before other work; add post-run archiving** (CL5; the order is CL1, CL2, CL3, CL5). Of the items below it draws on 6
   (Fabric W4 and W7), 7 (V1a's page work, in part pulled forward) and 20 (E7).
2. **The squad's adoption, what is owed** (its [canvas-backbone-adoption brief](https://github.com/CraigHutchinson/Sub0Squad/blob/main/docs/sessions/canvas-backbone-adoption.md); track both plans). Start consumer integration once the Sub0Canvas backbone backlog is near complete. On the squad's side, needing a real model: the short T0 comparison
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
5. **Views and sessions, the limits** ([VIEWS.md](VIEWS.md) section 8): the quick ones as tests or `SessionPolicy` data, one at a time; the ones that need design (a per-scope change index, a canvas undo, paging inside a form) after. The channel (R-PIN-8, with Fabric W4), presence
   and peer patches (R-PIN-13) stay planned; the seams are in place.
6. **Sub0Fabric** (its own repository; F0 is lifted and CI is green): W2's rest (the read-only Sub0Log codec adapter, the budgets as benchmarks), **W3** the `query-1` protocol and the projection shared with `layeredJson`, with transport-independent contract tests;
   **W4** the transports: the `IHttpFront` / `IHttpClient` seam, implementation A (Sub0Squad's HTTP/1.1 lifted onto Platform `net`, plus SSE), implementation B (Boost.Beast), the HTTP/2 route ([DECISIONS.md](DECISIONS.md) section 9); Canvas itself stays free of I/O (R-BB-7);
   **W5** Sub0Squad's journal onto Fabric behind an option off by default (frames against lines: `lines` is the journal-1 file unchanged, `frames` is checksummed), the work overview reading through the merged reader, a deep link from a portal row to its canvas view;
   **W6** Canvas events on Fabric, the git-ref store (lifted from the one built in `app/`) and the git-notes and SQLite proofs of concept beside the directory store (one store contract suite for all); **W7** the viewer shell integration (view definitions as data, work items as items, the optional Node viewer from the shared projection). Item 1 draws on W4 (the provider's transport) and W7 (the home of the shell's contracts, settled before FD5).
7. **V1a, the live views** (the mounting and keyed pane patches landed with item 1; [AUTHORING.md](AUTHORING.md) section 3.1; K0 shows 8 of 10 interactions breach their budget on 1,590 files): the `serve` process and its transports over the built query layer; the page's JS windowing and event-scoped updates (the file tree and file content
   on demand come from the lazy browse source through VC4 to VC7 of [one viewer](#one-viewer-the-critical-path-of-item-1), not from the snapshot executable; the block list in its chosen shape, scoped and windowed), until `node tools/k0/run.mjs` reports PASS and its baseline is re-recorded; a store-side index so a selective layer filter costs its matches; a text backing from git. The [Wasm outline experiment](NATIVE_PROTOCOL.md#webassembly-viewer-proving-ground) proved native/Wasm reader parity and stays opt-in after the browser comparison. Then **V1 comments** (comment, reply and resolve from the page, over the review command handler) and the rest of **V2**; acceptance is a real review round on this repository's docs, recorded as a scenario (the scenario runner of [AUTHORING.md](AUTHORING.md) section 6 is part of it).
   **First, and alongside V1a: the rest of the [agent review work](sessions/agent-review/README.md)** ([AGENT_REVIEW.md](AGENT_REVIEW.md); `sub0canvas review` is built): block ids in command-line anchors and a real round on this repository, `FileLog` on the shared codec, the review cost metrics, and the round across two clones.
8. **V0 completion** ([sessions/v0-worktree-snapshot.md](sessions/v0-worktree-snapshot.md)): finish Markdown blocks (Setext and nested section scopes) and render them in the viewer, the worktree's uncommitted state as a last turn, merge commits titled by the change they merge.
9. **Block discovery D1, D2** ([BLOCK_DISCOVERY.md](BLOCK_DISCOVERY.md) 2.1 lists the open D0 faults): the conformance corpus per language with hand-checked outlines; data formats (YAML, JSON, XML, Markdown) through the one outliner; the policy that skips unnamed nodes; `index.outliners` in the snapshot, one reviewed batch
   with the format change.
10. **S1's last 120 bytes and S2** ([SCALE.md](SCALE.md) 6.3): 319 B per block against the 200 B target (an expected failure in `perf/metrics.json`): the event log behind a cursor, the public `Block`'s id and signature strings; the merge pass over live blocks; sketches and per-path checkpoints; the per-user
    cache shared across clones (A19); expiry of retired blocks; `layeredJson` and the query `events` page are a few percent slower since the id width grew. **S0's rest** ([sessions/s0-scale-harness.md](sessions/s0-scale-harness.md)): 10^7 and streamed 10^9 lines, profile B in the benchmarks, change sets with known lineage, the index's identities against the truth.
    B1's rest: compact the item itself (interned writers, sources and layers; an out-of-line transition; ~200 B needs a columnar layout), extension-state checkpoints for the B2/B3 reducers, a lamport-keyed tail for a merged multi-writer log.
11. **G1's rest and P0-P2**: scale the [local Git browse session and libgit2 comparison](GIT_SOURCE.md) to wider repositories (the private monorepo's CLI and libgit2 arms are measured in VC7) and complete the persistent CLI control; the truth on real histories (S3: sibling projects and the Linux kernel; the owner approves each download); persisted checkpoints (needs a `BlockIndex` reader, distinct from the [binary live block table](BACKBONE.md#git-replay-and-frontends)); a stopping revision on `history`; branch-to-main `carry` with `mergeBase`. Then **P0** changes from local git
    (footprints at block level, hunk fingerprints, stacks; S0's change sets as truth), **P1, P2** overlap, conflict and lineage (carved-from, supersedes, integrates, depends-on, ports; spike coverage), checked also on the owner's private reference topic, numbers only. First the change-view gaps the mirror
    exposes ([CHANGE_VIEWS.md](CHANGE_VIEWS.md) section 10: reverted state, stale stacks, evil merges, file footprints, guards, column units, case-only paths, regenerated files).
    <a id="desktop-viewers"></a>
    **Desktop viewers** (parallel with Web V1a). The native Qt and Python viewers use the pinned Git browse API and share VC4's contract suite. Qualify additional platforms,
    run the comparative walk against the Canvas shell once VC7 retargets it, and follow the [desktop brief](sessions/desktop-viewers.md). Backlog syntax highlighting through a language-extensible token provider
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
17. **Consolidation, from the 2026-11-30 review** (each its own change, in this order):
    a. The tools' JavaScript git runners clear the inherited `GIT_*` variables for the child, as `app::runGit` does and `tools/agent-smoke` does for its own.
    c. `browse` answers in the shared envelope: moved to VC4 and VC5 of [one viewer](#one-viewer-the-critical-path-of-item-1). What stays here: `app/` stops including the private `lib/src` headers.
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
    without a polling script, and item 22's remote transcript can use the same feed. Related command-line work still open: `inbox`, `reply`, `state` and `serve`
    ([AUTHORING.md](AUTHORING.md) section 3), `events` paged by frontier (item 20), and the persistent CLI control (item 11).
    `review inbox --wait` ([AGENT_REVIEW.md](AGENT_REVIEW.md) section 2) polls once a second and sees only the local refs; fetching is open.
24. **Generate the third-party license registry** ([brief](sessions/dependency-license-registry.md)). Use the dependencies resolved by CMake to generate
    the registry, release notices and SPDX SBOM from one inventory. Prove the approach on the Tree-sitter grammars and optional viewers, then gate
    missing or changed license evidence in CI. Reuse that inventory for the Tree-sitter notices once it reproduces the existing attributions.
25. **Safe Canvas writes and Unix-style tooling** ([Astra-reviewed brief](sessions/write-tooling.md)). Start with virtual draft files that materialize through
    create-if-absent, directional insertion with explicit newline policy, and last-put reads. Then prove guarded continuation seams and ordered batches with
    typed references and transactional publication. Define a narrow Unix-style CLI and tool subset first, with exact patching and constrained awk/sed later.
    Reuse the edit-bound and scratch-block contracts, and give every tool explicit defaults and repair hints.
26. **Production-readiness naming review** (owner, 2026-12-06). Consider **Mylar** as a candidate name for Sub0Canvas when the project is ready
    for production consideration. The name decision is open. At that review, assess name availability and the impact on repository links,
    packages, CLI names, and consumers. Any rename depends on the review and an explicit decision.
