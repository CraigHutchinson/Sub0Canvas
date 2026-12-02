# Where Sub0Canvas stands (2026-12-02)

Status: living. Rewritten at the end of each working session. What is next is [BACKLOG.md](BACKLOG.md); why things are as they are is [DECISIONS.md](DECISIONS.md); a task with its own brief is in [sessions/](sessions/README.md).

## What exists

Released: **v0.5.0** (the full tier green: Linux GCC and Clang, Windows MinGW); Sub0Squad pins v0.3.0 and takes v0.5.0 through a pull request ([INTEGRATION.md](INTEGRATION.md)). It is v0.4.0 plus the C++23 adoption, the one-format cleanup (one `layered-doc-1` shape, one copy of each helper, guarded by `check_one_account`; the golden fixtures are converted, not verbatim), the native block-table protocol and its Wasm proof, the Git browse session (Web, optional libgit2, optional Qt viewer), and local MSVC and Windows Clang builds.

| area | design doc |
|---|---|
| canvas: revisions, transactions, rebase, revert, tolerant edits, atomic `applyReply`, turn control, folded views | [CANVAS.md](CANVAS.md) |
| block index (compact and lazy, deterministic birth ids), identity rules, the issues layer, `layered-doc-1` | [LAYERED_DOCUMENT.md](LAYERED_DOCUMENT.md), [SCALE.md](SCALE.md) 6.3 |
| block discovery behind a provider seam (`braces@4`, `indent@2`) | [BLOCK_DISCOVERY.md](BLOCK_DISCOVERY.md) 2.1 |
| store core, event log (`FileLog`), inboxes, claims and notes, source anchors and the resolver | [BACKBONE.md](BACKBONE.md) (the "As built" paragraphs of sections 3 to 5) |
| git document source, per-scope `RevisionIndex`, `sub0canvas history`, `sub0canvas snapshot` | [BACKBONE.md](BACKBONE.md) section 6, [SCALE.md](SCALE.md) 6.2 |
| the query layer `query-1` (pure, no transport) | [QUERY.md](QUERY.md) |
| views and sessions: pinned and tip workers, four refresh forms, containment | [VIEWS.md](VIEWS.md) section 8 |
| Web layer viewer and interactive demo | [README.md](../README.md#web-viewer-for-layered-documents), [K0.md](K0.md) |
| Web Git browser and optional Qt desktop viewer for pinned revisions | [GIT_SOURCE.md](GIT_SOURCE.md#pinned-browse-sessions), [desktop walkthrough](../README.md#optional-native-desktop-viewer) |
| the native block-table protocol (`sub0canvas_protocol`), the Wasm reader proof, the opt-in C++26 verifier | [NATIVE_PROTOCOL.md](NATIVE_PROTOCOL.md) |
| the mock squad: a consumer project over the public API, 22 scenarios, the consumer contract | [MOCK_SQUAD.md](MOCK_SQUAD.md) |
| the library as modules the build enforces, with area test and timing gates | [MODULES.md](MODULES.md), [TESTING.md](TESTING.md) "Area gates" |
| agent review: `sub0canvas review`, the `review-1` handler, per-writer acknowledgement and the `fabric-ref-1` git ref store, proved by Sub0Fabric's contract suite; a Claude Haiku 5.5 low-effort worker completed the [agent smoke](TESTING.md#the-agent-smoke) 3 of 3 times | [AGENT_REVIEW.md](AGENT_REVIEW.md) |
| the scale harness (seeded corpus, `Sub0Canvas_Bench`, deterministic metrics in every tier, timing local) | [TESTING.md](TESTING.md), [SCALE.md](SCALE.md) 6.0 |
| the synthetic mirror (an invented project, its truth and edge cases) | [MIRROR.md](MIRROR.md) |
| requirements and the proving ladder | [REQUIREMENTS.md](REQUIREMENTS.md), [TESTING.md](TESTING.md) |

Designed, not built: the authoring tool beyond the snapshot ([AUTHORING.md](AUTHORING.md)), change views ([CHANGE_VIEWS.md](CHANGE_VIEWS.md)), GitHub and the other adapters, the channel and presence ([VIEWS.md](VIEWS.md)), Sub0Fabric's transports.

## Next

**Folding is a core feature being made solid (owner, 2026-12-02).** Read [FOLDING.md](FOLDING.md): the owner's words, the model (targets, five detail levels,
requests, budget, annotations), the review of the region view, one view over one file or many (section 11), the module plan (section 12), and pluggable sources
and layers shown inline (section 13). Requirements: R-FOLD in [REQUIREMENTS.md](REQUIREMENTS.md).
* **Done (slice F0):** one marker reader for views and claims, `regionView` fixed (`lib/src/blocks.cpp`, `lib/src/outline.cpp`). Nothing calls `regionView` yet.
* **Next, in order (section 13.3):** M1 and M2 (folding is its own module) are done; then M3, M4 (one renderer, then a `fold` command), F2, F3, O1, F4, O2, F5 to F8.
* **Consumer plan:** Sub0Squad's [many writers on one file](https://github.com/CraigHutchinson/Sub0Squad/blob/main/docs/sessions/many-writers-after-backbone.md)
  waits for backbone steps K1 to K4; K0 (region folds) is done.
* **Keep a clean ship:** a slice that brings a better mechanism removes what it replaces.

**Performance gate, for now (owner, 2026-12-02):** "Push with skip for now, we are making major rework so expect baselines may be out of date. We will iterate on
performance in a later milestone once the feature backbone is Complete." A push whose only failure is the timing gate may skip **that gate only**: build,
quick tier and the private-name check still run. To do so, move `build/default/sub0perf_tooling_dir.txt` aside for the push and put it back (the hook then warns
that the timing gate did not run). Say so when reporting the push. Re-baselining is a task of that later milestone.

**The next milestone is the Canvas backbone, which includes the Canvas viewer as the backbone of the portal view (owner, 2026-12-01).** The squad's side is its
[backbone plan](https://github.com/CraigHutchinson/Sub0Squad/blob/main/docs/sessions/canvas-backbone-adoption.md) (backlog item 2 here); the viewer part is the front door (backlog item 1,
[brief](sessions/canvas-front-door.md)), and none of it is built.

**Later on 2026-12-01 (pushed):** a page's inline script is script, so an `.html` or `.htm` outline gets script placeholders, not C++ ones (`lib/src/outline.cpp`); a symbol edit whose signature carries the indentation but whose closing line does not no longer lands its first line twice indented (`lib/src/canvas.cpp`); both are pinned in `lib/tests`. The design for finding blocks by content in mixed-language files, and discovery that arrives in pieces with the view first, is [BLOCK_DISCOVERY.md](BLOCK_DISCOVERY.md) 4.8 (backlog order of work D4; design only). On the Squad side the canvas loop now writes a per-attempt store log and the daemon projects the work graph as an `orchestration` layer, both behind `SUB0SQUAD_STORE=1` and off by default; no viewer reads them yet (front door, item 1).

What is left of the [agent review](sessions/agent-review/README.md) is four packages; 03, 05 and 06 can start now. The shared log, cursor and
envelope contracts they build to are settled ([DECISIONS.md](DECISIONS.md) section 11; backlog item 20). The Sub0Squad PR is backlog item 2.
Start the next session at [BACKLOG.md](BACKLOG.md).

## Known gaps

* Agent review is proved on temporary repositories locally on one Windows machine and by the Linux CI smoke, whose first run (2026-12-01, `7ec88b3`) failed only `check_deps_policy`, which scanned the dependencies fetched inside the checkout (since fixed in the check); no real round on this repository has run. Command-line anchors carry no block id.
* Timing of that work (2026-12-01, Clang, interleaved A/B against `7dfa4de`): the 2 inbox and 18 query rows are unchanged within tolerance (the cold inbox read, which now also indexes by writer, +4.7%). The store area gate failed one row, `store emit 1e4 tags in order`, at +21.7% over the committed baseline; the A/B puts the two builds 0.2% apart (20 rounds), so the work did not cause it. The baseline names no compiler and was not accepted anew; why it differs is not established, and the pre-push gate's GCC build has not been timed.
* No golden attempt has compiler diagnostics at several places, so the golden replay checks test failures only (R-U1-4); the owner-run re-capture replaces the golden fixtures.
* Heap per block is 319 B against the 200 B target (an expected failure in `perf/metrics.json`); `BlockIndex` has no reader, so checkpoints are not persisted.
* Block discovery: the open faults are listed in [BLOCK_DISCOVERY.md](BLOCK_DISCOVERY.md) 2.1; Markdown ATX headings have blocks. YAML, JSON and XML providers remain planned.
* The gate cannot judge four timing rows, and many older baseline values are far above today's times ([TESTING.md](TESTING.md#baseline-coverage-2026-11-30)); a confirmed regression makes a push slow ([TESTING.md](TESTING.md), "What a push waits for").
* The hosted full tier has no MSVC, sanitizer or macOS leg. Run once for v0.5.0 (2026-11-30): MSVC passed; ASan and UBSan passed after two fixes (a test and the benchmark allocator); **macOS does not build** ([TESTING.md](TESTING.md), "Legs outside the full tier"). `cmake/platform_msvc.cmake` patches the pinned Sub0Platform until its pin supports MSVC.

## Where things are

Repository: [github.com/CraigHutchinson/Sub0Canvas](https://github.com/CraigHutchinson/Sub0Canvas) (public). Consumer: [Sub0Squad](https://github.com/CraigHutchinson/Sub0Squad), whose canvas loop is `src/canvas_agent.cpp` and whose measurements are its `docs/LAYERED_DOCUMENT.md`. Family CI standard: CraigHutchinson/.github `docs/ci-strategy.md`.
