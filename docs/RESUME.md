# Where Sub0Canvas stands (2026-12-07)

Status: living. Rewritten at the end of each working session. What is next is [BACKLOG.md](BACKLOG.md); why things are as they are is [DECISIONS.md](DECISIONS.md); a task with its own brief is in [sessions/](sessions/README.md).

## What exists

Released: **v0.5.0**. Sub0Squad builds from `main` while both are in development ([INTEGRATION.md](INTEGRATION.md)).

| area | design doc |
|---|---|
| canvas: revisions, transactions, rebase, revert, tolerant edits, atomic `applyReply`, turn control, folded views | [CANVAS.md](CANVAS.md) |
| block index (compact and lazy, deterministic birth ids), identity rules, the issues layer, `layered-doc-1` | [LAYERED_DOCUMENT.md](LAYERED_DOCUMENT.md), [SCALE.md](SCALE.md) 6.3 |
| block discovery behind a provider seam (Tree-sitter for Python, CMake, C, C++, JavaScript, HTML, CSS, JSON and Markdown; `braces@5` for the brace languages still without one), the language decided by content, embedded languages included | [BLOCK_DISCOVERY.md](BLOCK_DISCOVERY.md) 2.1 |
| store core, event log (`FileLog`), inboxes, claims and notes, source anchors and the resolver | [BACKBONE.md](BACKBONE.md) (the "As built" paragraphs of sections 3 to 5) |
| git document source, per-scope `RevisionIndex`, `sub0canvas history`, `sub0canvas snapshot` | [BACKBONE.md](BACKBONE.md) section 6, [SCALE.md](SCALE.md) 6.2 |
| the query layer `query-1` (pure, no transport) | [QUERY.md](QUERY.md) |
| store-backed layers in snapshots, queries and scoped live/archive/replay, typed backlinks, and viewer layer metadata and links | [LAYERED_DOCUMENT.md](LAYERED_DOCUMENT.md), [scoped layer cuts](QUERY.md#scoped-document-layers) |
| semantic link receipts, policy audits and bounded link-health reads | [BACKBONE.md](BACKBONE.md#link-receipts-and-policy), [QUERY.md](QUERY.md) |
| views and sessions: pinned and tip workers, four refresh forms, containment | [VIEWS.md](VIEWS.md) section 8 |
| Web layer viewer and interactive demo | [README.md](../README.md#web-viewer-for-layered-documents), [K0.md](K0.md) |
| versioned extension views with bounded list, table and compound graph renderers | [EXTENSIONS.md](EXTENSIONS.md) |
| C++ Qt and Python Qt viewers for pinned Git revisions, and the Web `git-browser.html` spike the Canvas viewer replaces | [GIT_SOURCE.md](GIT_SOURCE.md#pinned-browse-sessions), [desktop walkthrough](../README.md#optional-native-desktop-viewer) |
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
* **Next:** F4's shared budget picker. Watch the C and C++ cold parse (about 0.9 ms median per file against 0.01 ms for `braces@5`, BLOCK_DISCOVERY.md
  4.5) on large histories. Move the consumer from legacy string presets, then continue with O2 and F5 to F8 in the [folding work packages](sessions/folding/README.md). F8 still needs to enforce the edit boundaries of folder, file and run rows in the project view.
* **Built:** the path hints at a language and the content decides, for files and for regions inside HTML and Markdown (BLOCK_DISCOVERY.md 4.2); unknown formats get no code blocks. CMake command targets reach the shared Git browse API. The CLI and structured folding API share the same target tree and renderer. Reply framing and file
  bounds are covered across all edit forms. [F6](sessions/folding/06-volatile-regions.md) owns the provisional virtual-region rule.
* **Where the 2026-12-07 session stopped:** the plan is in [BACKLOG.md](BACKLOG.md): one viewer first ([viewer-consolidation.md](sessions/viewer-consolidation.md), steps VC4 to VC10, none built), then the other brace languages one change each ([rollout brief](sessions/treesitter-language-rollout.md)). Golden fixtures are gone: a future reference fixture is a generator and harness here, never a consumer's run. Open and not started: copying a block reference from a right-click in every viewer (backlog, One viewer). Not verified: layer items attached to identities the C/C++ switch left unplaced (191 on this tree, uncategorised), the Qt viewer beyond `test_desktop` and a launch, and Sub0Squad's tests against the new provider (its pin is its own pull request). The Windows toolchain needs `C:/msys64/ucrt64/bin` on PATH in Git Bash or compiles and executables fail silently; `test_review_cli` can time out under load and passes alone.
* **Consumer plan:** Sub0Squad's [many writers on one file](https://github.com/CraigHutchinson/Sub0Squad/blob/main/docs/sessions/many-writers-after-backbone.md)
  waits for backbone steps K1 to K4; K0 (region folds) is done.
* **Provider follow-ups:** simultaneous text edits and provider changes emit normal retirement or merge events. Name lookup uses the provider's
  local and qualified names. CMake command browse rows carry distinct view IDs, and the shared outline predicates keep view-only commands outside SYMBOL edits.
* **Keep a clean ship:** a slice that brings a better mechanism removes what it replaces.

**Backlog session of 2026-12-07 (merged pull requests #30 to #37 and after).** Open review findings are gathered in one
[table](BACKLOG.md#open-review-findings); those left there wait for a decision, a measurement or the squad. V0's code parts are built. The browse contract
(VC4) is written as **proposed** and wants its review. VC5 to VC8 wait for [pull request 31](https://github.com/CraigHutchinson/Sub0Canvas/pull/31), which
changes the browse session and the viewer they rebuild. Sub0Squad adoption is parked (owner, 2026-12-07). [Cleanup rounds still wanted](BACKLOG.md#cleanup-rounds-still-wanted).
Checks ran on Linux with GCC 15 and Node; CI's GCC 14 smoke gates each merge. The private-name check does not run on that machine, so those pushes were
not checked by it.

**Performance gate, for now (owner, 2026-12-02):** "Push with skip for now, we are making major rework so expect baselines may be out of date. We will iterate on
performance in a later milestone once the feature backbone is Complete." A push whose only failure is the timing gate may skip **that gate only**: build,
quick tier and the private-name check still run. To do so, move `build/default/sub0perf_tooling_dir.txt` aside for the push and put it back (the hook then warns
that the timing gate did not run). Say so when reporting the push. Once the core Canvas backbone backlog is complete, capture the Sub0Perf timing baseline
on this machine. Verify the baseline with the optimized build and use interleaved optimization benchmarks as milestone evidence.
[Backbone performance acceptance](BACKLOG.md#backbone-performance-acceptance) records the workloads and pass conditions.

**One viewer first (review, 2026-12-07).** The Canvas shell loads only whole documents: its provider returns full snapshots, and `/snapshot` took 34 s
for six turns of one folder of about 120 files on the private monorepo (467k files). The lazy pinned browse session costs about 250 ms per op there,
and it serves only the `git-browser.html` spike and the desktop viewers. The [one-viewer brief](sessions/viewer-consolidation.md) orders the work. Its
critical path is one `query-1` contract for browse, then a lazy document in the shell, then `index.html?repo=&rev=`, then removing the Git browser
page. It comes before the front door's remaining FD items. The transport conflict between AUTHORING.md section 3 and DECISIONS.md section 5 is recorded
as provisional in [DECISIONS.md](DECISIONS.md) section 9.

**The next milestone is the Canvas backbone, which includes the Canvas viewer as the backbone of the portal view (owner, 2026-12-01).** The squad's side is its
[backbone plan](https://github.com/CraigHutchinson/Sub0Squad/blob/main/docs/sessions/canvas-backbone-adoption.md) (backlog item 2 here); the viewer part is the front door (backlog item 1,
[brief](sessions/canvas-front-door.md)). The [capture and lifetime](sessions/capture-and-lifetime.md) prerequisite now guards directory writer admission,
sealing, and removal. Directory archives verify the full inventory and flush files before publication, with directory sync on POSIX.
The native `scope` commands seal, archive, verify and export verified events. The store event query applies hidden-tag policy and resumes by Fabric frontier with bounded paging.
[FD11](sessions/canvas-front-door.md) carries document-qualified anchors through the store. Live, archived and offline scoped cuts use the
native resolver against the exact publication. The viewer presents the origin, navigates probable and exact display placements, and reports orphans.
[FD13 context links](QUERY.md#shareable-viewer-context-links) resolve exact visible targets and reopen verified archive frontiers. Durable live pins remain open.
The viewer mounts in independent hosts, patches panes by key, and receives live snapshots, event cuts and growing text from fixtures. The native archive
and live scope providers deliver policy-filtered events. Source-bearing archives support reopening a pin at the recorded publication. The Canvas-owned
[extension registry](EXTENSIONS.md) adds data-driven pages and panels to the shell. The native live provider delivers exact source versions from an
operator-selected bundle at the end of a cut. Its text reader serves live channels and paged saved transcripts from authorized control items in both live
and archived stores. Scoped publications preserve same-turn source history. Activity receipts bind live follow, held links and replay to exact published source. The Canvas-only two-lane fixture exercises live follow, archive pin reopening and offline replay with a saved transcript. Windows directory durability, general captured-body reachability and consumer capture remain open. Start Sub0Squad integration once the Sub0Canvas backbone backlog is near complete.

Also open: the [agent review](sessions/agent-review/README.md) has one package left, run with the owner (the shared contracts are settled,
[DECISIONS.md](DECISIONS.md) section 11). The whole ordered list is [BACKLOG.md](BACKLOG.md). **What has been done is in `git log`.**

## Session handoff

| Area | Remaining work and owner |
| --- | --- |
| Front door | [One viewer](sessions/viewer-consolidation.md) VC4 to VC10 first (VC4 to VC8 the critical path); then FD4 durable live pins and frontier replay, FD6 commands and confirmations, FD7 windowing, FD10 presence, and FD11 binding across multiple receiving documents. FD13 already reopens verified archive frontiers. [Front-door brief](sessions/canvas-front-door.md) |
| Folding and outlining | Shared budget accounting, level projection, preset migration, and F5 to F8. The folding index also tracks the requirement-to-test audit. [Folding packages](sessions/folding/README.md) |
| Authoring and tooling | Virtual drafts and materialization, directional editing, last-put reads, guarded continuation, atomic batches, and the narrow Unix-style command set. [Write-tooling brief](sessions/write-tooling.md) |
| Evidence and release | Producer capture, general body reachability and Windows durability. The real review round and two-clone proof are tracked separately. Capture the host timing baseline after the core Canvas backlog. [Capture and lifetime](sessions/capture-and-lifetime.md) · [Agent review](sessions/agent-review/README.md) · [Performance acceptance](BACKLOG.md#backbone-performance-acceptance) |
| Follow-up reviews | HTML folding and grammar rollout, the dependency license registry, cross-viewer performance and visual fidelity, and optional similarity and semantic search have their own backlog entries. Review Mylar as a candidate name at production readiness. [Backlog](BACKLOG.md) |

## Known gaps

* Agent review is proved on temporary repositories locally on one Windows machine and by the Linux CI smoke, whose first run (2026-12-01, `7ec88b3`) failed only `check_deps_policy`, which scanned the dependencies fetched inside the checkout (since fixed in the check); one round on a clone of this repository ran (2026-12-07); none with the owner or across two clones.
* Timing of that work (2026-12-01, Clang, interleaved A/B against `7dfa4de`): the 2 inbox and 18 query rows are unchanged within tolerance (the cold inbox read, which now also indexes by writer, +4.7%). The store area gate failed one row, `store emit 1e4 tags in order`, at +21.7% over the committed baseline; the A/B puts the two builds 0.2% apart (20 rounds), so the work did not cause it. The baseline names no compiler and was not accepted anew; why it differs is not established, and the pre-push gate's GCC build has not been timed.
* Heap per block is 319 B against the 200 B target (an expected failure in `perf/metrics.json`); `BlockIndex` has no reader, so checkpoints are not persisted.
* Block discovery: the open faults are listed in [BLOCK_DISCOVERY.md](BLOCK_DISCOVERY.md) 2.1; Grammars for TypeScript, YAML, XML and the rest come with the [tree-sitter rollout](sessions/treesitter-language-rollout.md).
* The VS Code Copilot SDK proof exposes a read-only fold tool for existing files. It cannot create or persist a Canvas transaction to the worktree, so an agent cannot yet author a new file through Canvas; see [the write-tooling receiving proof](sessions/write-tooling.md#editor-tool-receiving-proof).
* The gate cannot judge four timing rows, and many older baseline values are far above today's times ([TESTING.md](TESTING.md#baseline-coverage-2026-11-30)); a confirmed regression makes a push slow ([TESTING.md](TESTING.md), "What a push waits for").
* The hosted full tier has no MSVC, sanitizer or macOS leg. Run once for v0.5.0 (2026-11-30): MSVC passed; ASan and UBSan passed after two fixes (a test and the benchmark allocator); **macOS does not build** ([TESTING.md](TESTING.md), "Legs outside the full tier"). `cmake/platform_msvc.cmake` patches the pinned Sub0Platform until its pin supports MSVC.

## Where things are

Repository: [github.com/CraigHutchinson/Sub0Canvas](https://github.com/CraigHutchinson/Sub0Canvas) (public). Consumer: [Sub0Squad](https://github.com/CraigHutchinson/Sub0Squad), whose canvas loop is `src/canvas_agent.cpp` and whose measurements are its `docs/LAYERED_DOCUMENT.md`. Family CI standard: CraigHutchinson/.github `docs/ci-strategy.md`.
