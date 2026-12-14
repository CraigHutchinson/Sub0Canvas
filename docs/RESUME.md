# Where Sub0Canvas stands (2026-12-13)

Status: living. Rewritten at the end of each working session. What is next is [BACKLOG.md](BACKLOG.md); why things are as they are is [DECISIONS.md](DECISIONS.md); a task with its own brief is in [sessions/](sessions/README.md).

## What exists

Latest published tag: **v0.6.4**. Whole-product version: **0.6.4** (library, CLI, Web viewer, MCP server, and Antigravity plugin; see [CHANGELOG.md](../CHANGELOG.md)). Sub0Squad builds from `main` while both are in development ([INTEGRATION.md](INTEGRATION.md)).

| area | design doc |
|---|---|
| canvas: revisions, transactions, rebase, revert, tolerant edits, atomic `applyReply`, turn control, folded views | [CANVAS.md](CANVAS.md) |
| block index (compact and lazy, deterministic birth ids) and its identity rules | [block identity](clean/block-identity/README.md); costs in [SCALE.md](SCALE.md) 6.3 |
| the issues layer, `layered-doc-1` | [LAYERED_DOCUMENT.md](LAYERED_DOCUMENT.md) |
| block discovery behind a provider seam (Tree-sitter for every language read: Python, CMake, C, C++, JavaScript, TypeScript, Go, Rust, Java, C#, Kotlin, Swift, Objective-C, Bash, PowerShell, HTML, CSS, JSON, YAML, TOML, XML and Markdown), the language decided by content, embedded languages included; which kinds carry identity set per document | [block discovery](clean/block-discovery/README.md) |
| store core, event log (`FileLog`), inboxes, claims and notes, source anchors and the resolver | [BACKBONE.md](BACKBONE.md) (the "As built" paragraphs of sections 3 to 5) |
| git document source, per-scope `RevisionIndex`, `sub0canvas history`, `sub0canvas snapshot` | [BACKBONE.md](BACKBONE.md) section 6, [sessions/scale-measurements.md](sessions/scale-measurements.md) 6.2 |
| the query layer `query-1` (pure, no transport) | [QUERY.md](QUERY.md) |
| store-backed layers in snapshots, queries and scoped live/archive/replay, typed backlinks, and viewer layer metadata and links | [LAYERED_DOCUMENT.md](LAYERED_DOCUMENT.md), [scoped layer cuts](QUERY.md#scoped-document-layers) |
| semantic link receipts, policy audits and bounded link-health reads | [BACKBONE.md](BACKBONE.md#link-receipts-and-policy), [QUERY.md](QUERY.md) |
| views and sessions: pinned and tip workers, four refresh forms, containment | [VIEWS.md](VIEWS.md) section 8 |
| the one Web viewer: layered documents, a repository read on demand, followed, pinned and replayed event sources, a mountable shell, interactive demo | [VIEWER.md](VIEWER.md), [provider seam](clean/provider-seam/README.md), [README.md](../README.md#web-viewer-for-layered-documents), [K0.md](K0.md) |
| one server, `sub0canvas serve`: browsing, folding, events, a confirmed edit of the working tree, presence and peers | [QUERY.md](QUERY.md#the-server-and-its-sessions) |
| the saved-view catalog: owned, versioned definitions with readers, in the C++ store | [VIEWS.md](VIEWS.md#9-saved-definitions-composition-and-catalog-review) |
| scope capture, sealing, archives and offline replay | [sessions/capture-and-lifetime.md](sessions/capture-and-lifetime.md), [QUERY.md](QUERY.md#offline-archive-replay) |
| versioned extension views with bounded list, table and compound graph renderers | [views and extensions](clean/views-and-extensions/README.md) |
| Antigravity plugin & MCP server (`canvas_fold`, `canvas_zoom`, `canvas_info`, `canvas_edit_section`, `canvas_batch`, `compact=text`, `SUB0CANVAS_WORKSPACE`, `*#TARGET`) | `antigravity/README.md`, `antigravity/skills/sub0canvas-folding/SKILL.md` |
| VS Code extension alpha (`0.1.0-alpha.1`, publishing parked) | `vscode-extension/README.md`, [BACKLOG.md](BACKLOG.md) item 27 |
| a local repository in the Web viewer, and C++ Qt and Python Qt viewers, each for a pinned Git revision | [GIT_SOURCE.md](GIT_SOURCE.md#views-pinned-at-a-commit), [desktop walkthrough](../README.md#optional-native-desktop-viewer) |
| the native block-table protocol (`sub0canvas_protocol`), the Wasm reader proof, the opt-in C++26 verifier | [NATIVE_PROTOCOL.md](NATIVE_PROTOCOL.md) |
| the mock squad: a consumer project over the public API, its scenarios and the consumer contract | [MOCK_SQUAD.md](MOCK_SQUAD.md) |
| the library as modules the build enforces, with area test and timing gates | [MODULES.md](MODULES.md), [TESTING.md](TESTING.md) "Area gates" |
| agent review: `sub0canvas review`, the `review-1` handler, per-writer acknowledgement and the `fabric-ref-1` git ref store, proved by Sub0Fabric's contract suite; a Claude Haiku 5.5 low-effort worker completed the [agent smoke](TESTING.md#the-agent-smoke) 3 of 3 times | [AGENT_REVIEW.md](AGENT_REVIEW.md) |
| the scale harness (seeded corpus, `Sub0Canvas_Bench`, deterministic metrics in every tier, timing local) | [TESTING.md](TESTING.md), [sessions/scale-measurements.md](sessions/scale-measurements.md) 6.0 |
| the synthetic mirror (an invented project, its truth and edge cases) | [MIRROR.md](MIRROR.md) |
| requirements and the proving ladder | [REQUIREMENTS.md](REQUIREMENTS.md), [TESTING.md](TESTING.md) |

Designed, not built: the authoring tool beyond the snapshot ([AUTHORING.md](AUTHORING.md)), change views ([CHANGE_VIEWS.md](CHANGE_VIEWS.md)), GitHub and the other adapters, the pushed channel and peers' pending patches ([VIEWS.md](VIEWS.md)), Sub0Fabric's transports.

## Next

1. **Folding**, a core feature being made solid (owner, 2026-12-02): [FOLDING.md](FOLDING.md), requirements R-FOLD. F4's shared budget picker, then the
   consumer's move off the string presets, O2 and F5 to F8 ([work packages](sessions/folding/README.md)). Watch the C and C++ cold parse on large histories
   ([block discovery](clean/block-discovery/README.md), costs).
   **The root** (owner, 2026-12-09): `sub0canvas fold DIR` prints a folded project or folder and the viewer draws the same answer
   ([DECISIONS.md](DECISIONS.md#14-the-terminal-is-the-product); [BACKLOG.md](BACKLOG.md#the-terminal-and-viewer-division) says what is left of the division).
2. **The viewer's front door** ([brief](sessions/canvas-front-door.md)) and [the server's list](BACKLOG.md#the-viewer-and-its-server-what-is-left).

Sub0Squad's adoption is parked (owner, 2026-12-07) until the major Sub0Canvas work is in place; it builds from `main`, and
[INTEGRATION.md](INTEGRATION.md) lists what breaks. The whole ordered list is [BACKLOG.md](BACKLOG.md). **What has been done is in `git log`.**

| Area | Remaining work |
| --- | --- |
| Authoring and tooling | Virtual drafts and materialization, directional editing, last-put reads, guarded continuation, atomic batches, a narrow Unix-style command set. [Write tooling](sessions/write-tooling.md) |
| Evidence and release | Producer capture, general body reachability, Windows durability, the review round with the owner across two clones. [Capture and lifetime](sessions/capture-and-lifetime.md) · [Agent review](sessions/agent-review/README.md) |
| Follow-up reviews | HTML folding and grammar rollout, the dependency license registry, viewer performance and visual fidelity, similarity search, a candidate name at production readiness. [Backlog](BACKLOG.md) |

## Known gaps

* Not run on the 2026-12-07 and 2026-12-08 changes: any timing; the private-name check (absent on the Linux machine, so those pushes were not checked by
  it); the Wasm page, K0, the screenshot tools and the walk benchmark; a rebuild of the Qt and Python viewers; the shell walk's libgit2, prefetch and control
  arms in Firefox; the folding lab in a browser since its catalog moved. Sub0Squad's full tier has not passed against the new outline providers (what still fails is in its own backlog).
* Not run on the 2026-12-09 changes: any timing since the committed baseline (the grouped index update, the longer merge chains and the hunk counting have no
  figure); the viewer's retry of a failed first read in a browser (node tests only; a bundle with the new hunk count was opened); the private-name check.
* Not run on the 2026-12-10 changes (#120–#122: the folding sandbox, fold labels, the terminal fold): any timing since the committed baseline.
* **A crash, unexplained (2026-12-09):** `Sub0Canvas_Bench_smoke` ended with exit code `0xc0000409` (a fail-fast abort) in one parallel quick-tier run inside the pre-push hook (Release, MinGW UCRT64 GCC 15.2). It passed alone (41 s) and in an earlier parallel run on the same sources; no output was kept. Record any recurrence here with its log, the load and the commit; run the hook's ctest with `--output-on-failure`.
  Recurrence (2026-12-11, commit `2933d7e`, a change of images only): `Sub0Canvas_Bench_metrics` (smoke) failed in the pre-push hook's parallel quick run (518 s); the hook kept no output. It passed alone in 40 s straight after.
* **VS Code extension alpha, publish parked (2026-12-11):** [vscode-extension/](../vscode-extension/) stages and packages with `npm run package`; the previous alpha was installed locally. Publishing to Open VSX waits on the namespace claim, [EclipseFdn/open-vsx.org#17109](https://github.com/EclipseFdn/open-vsx.org/issues/17109) ([BACKLOG.md](BACKLOG.md) item 27).
* **MCP host portability:** one server and skill stage into Antigravity, Claude Code, a Codex local marketplace and a VS Code VSIX; package and provider mocks pass, while in-host discovery remains to be proved. Named edits now use certified structured spans and batches publish at most one worktree file. Canonical claim overlap, durable multi-file publication and a comparable cross-runner shootout remain open ([brief](sessions/mcp-portability.md), [write tooling](sessions/write-tooling.md)).
* The Windows toolchain needs `C:/msys64/ucrt64/bin` first on PATH: without it the build stops at `sub0canvas_toolchain_check` ([toolchain gate](../cmake/toolchain_gate.cmake)), which names the directory; `test_review_cli` can time out under
  load and passes alone.
* Agent review is proved on temporary repositories locally on one Windows machine and by the Linux CI smoke, whose first run (2026-12-01, `7ec88b3`) failed only `check_deps_policy`, which scanned the dependencies fetched inside the checkout (since fixed in the check); one round on a clone of this repository ran (2026-12-07); none with the owner or across two clones.
* Timing of that work (2026-12-01, Clang, interleaved A/B against `7dfa4de`): the 2 inbox and 18 query rows are unchanged within tolerance (the cold inbox read, which now also indexes by writer, +4.7%). The store area gate failed one row, `store emit 1e4 tags in order`, at +21.7% over the committed baseline; the A/B puts the two builds 0.2% apart (20 rounds), so the work did not cause it. The baseline names no compiler and was not accepted anew; why it differs is not established, and the pre-push gate's GCC build has not been timed.
* Heap per block is 319 B against the 200 B target (an expected failure in `perf/metrics.json`); `BlockIndex` has no reader, so checkpoints are not persisted.
* Block discovery: what is open is in the [block discovery plan](clean/block-discovery/plan.md).
* The VS Code Copilot SDK proof exposes a read-only fold tool for existing files. It cannot create or persist a Canvas transaction to the worktree, so an agent cannot yet author a new file through Canvas; see [the write-tooling receiving proof](sessions/write-tooling.md#editor-tool-receiving-proof).
* The gate cannot judge four timing rows, and many older baseline values are far above today's times ([TESTING.md](TESTING.md#baseline-coverage-2026-11-30)); a confirmed regression makes a push slow ([TESTING.md](TESTING.md), "What a push waits for").
* The hosted full tier has no MSVC, sanitizer or macOS leg. Run once for v0.5.0 (2026-11-30): MSVC passed; ASan and UBSan passed after two fixes (a test and the benchmark allocator); **macOS does not build** ([TESTING.md](TESTING.md), "Legs outside the full tier").

## Where things are

Repository: [github.com/CraigHutchinson/Sub0Canvas](https://github.com/CraigHutchinson/Sub0Canvas) (public). Consumer: [Sub0Squad](https://github.com/CraigHutchinson/Sub0Squad), whose canvas loop is `src/canvas_agent.cpp` and whose MCP/folding measurements are in its `docs/proving/shootout/README.md`. Family CI standard: CraigHutchinson/.github `docs/ci-strategy.md`.
