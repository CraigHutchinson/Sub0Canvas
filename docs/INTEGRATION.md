# Integration with Sub0Squad: an iterative, parallel proving loop

Status: living. The process every change the squad consumes follows.

Sub0Squad ([github.com/CraigHutchinson/Sub0Squad](https://github.com/CraigHutchinson/Sub0Squad)) is this library's first and most demanding consumer.
It is where a change meets real models and real agent loops. But it is **not** where a change is first proved: every change is proved here first, by
the ladder in [TESTING.md](TESTING.md), and only then integrated, one iteration at a time, as the Sub0Squad side of it.

## How Sub0Squad consumes the library

* `cmake/dependencies.cmake` follows `main` during development (owner, 2026-12-02): `CPMAddPackage(NAME Sub0Canvas GIT_REPOSITORY https://github.com/CraigHutchinson/Sub0Canvas.git GIT_TAG main NO_CACHE TRUE)`. A production release pins a tag.
* **Which revision is built.** On the owner's machine `CPM_Sub0Canvas_SOURCE` names a sibling checkout, which beats the ref: a change here is used by the next build there with no tag or push. CI has no checkout and fetches `main`, so **push the library before the consumer change that needs it**, and expect a breaking `main` to turn the consumer's CI red until its half is pushed. This repository's own dependencies: AGENTS.md "Dependencies".
* `include/sub0squad/{outline,edits,canvas,doc_layers}.hpp` are forwarding headers (`using namespace sub0canvas`), so squad code is unchanged.
* What stays in Sub0Squad: the canvas loop (`src/canvas_agent.cpp`: `layeredVerdict`, READ ISSUE, the `SUB0SQUAD_ISSUE_LAYER` and
  `SUB0SQUAD_ISSUE_INLINE` switches, `layers/turn-N.json` per turn), the shim that passes those switches to jobs (`src/shim.cpp`), the gate's
  `failures.txt` (`src/harness_common.cpp`), and the tests `test_canvas_agent` and `test_blocks` (whose recorded replies in `tests/data/replies`
  exercise the edits code).
* A local build cannot show what CI will fetch: after pushing the consumer, read its CI run.
* The migration plan, phase by phase, lives with the consumer: its [canvas-backbone-adoption brief](https://github.com/CraigHutchinson/Sub0Squad/blob/main/docs/sessions/canvas-backbone-adoption.md).

## One iteration

1. **Here: build and prove.** Make the change on a branch or on `main` (the owner's single-maintainer flow), climb the rungs its kind requires
   (TESTING.md, the last table), and update the design doc it touches. Commit as you go.
2. **Here: push.** The full tier and a version tag are for a release (owner-run); an ordinary iteration needs neither.
3. **Sub0Squad: the squad side** (an adapter, the loop's use of a new API, a switch to measure it), with tests, pushed after this repository.
4. **Sub0Squad: prove it there.** Locally: `test_blocks`, `test_canvas_agent` and the full suite. When what a model sees changes: a tier 0 A/B with an
   off arm, 5 runs per arm or more (Sub0Squad `validation/tiers/run_t0.sh`, `gate_t0.py`). Write the result into Sub0Squad's `docs/proving/experiments.md` (or `docs/proving/shootout/README.md` for MCP/folding runs),
   every regression named.
5. **Keep or revert** as the squad's evidence supports. A regression found at step 4 goes back to step 1 here, as a new iteration.

**Parallel work.** Iterations that touch different parts proceed in parallel; where the owner's standing rules ask for a pull request, one per iteration.

**The PRs are also test data (dogfooding).** The GitHub project view (BACKBONE.md G2) is first validated on real pull requests with review
comments: this repository's and Sub0Squad's integration PRs. Write integration PRs with that in mind: real review comments on real lines, kept, not
squashed away, and links between the PR, the tag and the doc section that records its evidence.

## Which iteration needs what

| change here | Sub0Squad PR? | evidence there |
|---|---|---|
| rendering a model sees | yes | tier 0 A/B, 5+ runs per arm, an off arm |
| identity rules or thresholds | yes | full suite; an A/B if issues move between blocks |
| index internals, no behaviour change | no change needed | full suite; golden files byte-identical |
| format additions (B0) | yes (the producer writes the new fields) | full suite; the viewer opens a real attempt |
| store, events, subscriptions, claims (B1-B3) | yes, each behind an option, off by default | full suite with the option on; byte-identical verdicts (B2) |
| git or GitHub adapters (G1-G5), scale (S0-S4) | not until the squad consumes them | none |

## Coordination

* The tier 0 engine (a local 35B behind llama-server on `127.0.0.1:8092`) is shared between sessions. Never restart or retune it, and never start a
  second server on its port. Coordinate A/B runs with whoever owns it.
* Run long A/Bs from a dedicated git worktree of Sub0Squad, so other sessions' rebuilds cannot replace the program mid-run.
* Owner's standing rules apply in both repositories: ask before downloads, installs or credentials,
  commit as you go, push and merge done work, never force-push or skip hooks.

## Unreleased / since v0.5.0

Changes on `main` since the latest published tag, v0.5.0, have not yet been released. The development
milestones v0.5.1–v0.6.2 and their compatibility changes are recorded in [CHANGELOG.md](../CHANGELOG.md);
those milestone tags have not been created. The entries below are changes since the v0.6.2 milestone.

### Breaking, not yet taken

- **A whole-text write names the revision it was shown.** `Canvas::replaceText` and `revertTo` take `baseRevision` with no default: the current revision, or 0
  for a file not yet on the canvas. Anything else is refused. A harness that writes what it just read passes `canvas.revision(path)`.
- **The three string views are gone:** `foldedViewFor`, `sectionViewFor` and `regionView`. A caller with a text in hand takes `foldText(path, text, spec)` and
  `renderFoldView`; `openNamed` opens the definitions it owns and `openAtLines` the functions a failure names. "Whole when it fits, else folded around the
  failure" is the caller's two calls (`foldViewCost` says whether it fits); the line under a folded view that says how to ask for lines is the caller's too.
  Every body folded with its container open (the old section view) is `FoldLevel::declarations` with `autoExpandBodyLines = 2`, so a body of one or two lines shows; a path-only READ
  answers with that.

### Additive and behaviour changes

- **Volatile regions and scratch blocks (additive),** `sub0canvas/virtual_blocks.hpp`; `FoldSpec::regions`; `bindClaimRegions` takes the store to bind a claim
  on a volatile region, and `applyWithinClaims` holds its claimant to it. A registry needs `registerVirtualBlockReducers`.
- **Project view over its budget (additive).** `FoldProjectView::over` says by how much the smallest view passes the maximum, and the notice says it.
- **The writer publishes several files at once** (`{publish, writes: [...]}`), creates a file only where nothing is (empty `base`), refuses a syntax error
  (CPython for Python), and a canvas batch may change several files. `materialise` (`app/worktree_write.hpp`) writes a source's tree into a folder.
- **A consumer's cost function (additive).** `FoldTextOptions::cost` prices each rendered line; budgets and floors are in its unit, and their notices say
  `units`. `foldViewCost`, `renderFoldView` and `budgetFoldViews` take the options by const reference.
- **The floor ranks from the focus (behaviour, rendered text changes).** After what was asked for and `nearest`: the files the focused ones include or import,
  their folders, then steps through the tree. Folders far from the focus close first.
- **Views keep folds (additive).** `ViewRecord::folds`, `Session::keepFold`, `dropFold` and `foldProject`; `advance` follows them. `view.hpp` now includes
  `outline.hpp`.
- **`foldSetting`, `foldTreeSetting`, `foldStructure` are in the library** (`outline.hpp`, namespace `sub0canvas`; the first two were `sub0canvas::io` in `app/`).
- **One writer and claim store (behaviour).** The MCP server writes through `sub0canvas edit` and claims through `sub0canvas claim`; `claims.json` and
  `cursors.json` are no longer written or read. `document.edit` refuses a change to a section another actor claims.
- **Outliners (behaviour, rendered text changes).** A `= default` or `= delete` member is a named declaration; a wrapped Python import is one import run;
  lines that only close scopes join the fold before them or print; Python definitions report `wholeLines`.
- **The store takes only UTF-8 (behaviour).** `putLayer` counts an item holding other bytes in `rejected`, and `putItem`, `setState`, `link` and `tag` return
  an error; before, the fold skipped it. A producer of compiler or model output checks `rejected` or replaces the bytes first.
- **Private items stay out of inboxes (behaviour).** An inbox no longer delivers a link or tag event that names a private item or tag. `hiddenStoreItem` and
  `visibleStoreEvent` take the tags asked for by name.
- **A partial checkpoint is refused (behaviour).** A checkpoint taken while a reducer holds state of its own (subscriptions, claims, views) says so, and
  `Store::restore` returns an error: replay the log.
- **A maximum holds with overlays (behaviour, rendered text changes).** With `workspaceBudget` and `overlays`, record rows are charged: content folds further,
  then rows give way to counts. A floor counts content only.
- **A view never cuts part-way (behaviour, rendered text changes).** A line over 1,000 bytes was shown cut with `(line N clipped after B bytes)`; it is now a
  one-line fold, `... (1 lines folded: N-N; one line of B bytes: READ LINES N-N)`, and `answerRead` returns it whole. Fold labels write names and includes whole
  and count what does not fit (`+N more`). A byte order mark is no longer printed. A consumer that asserts on rendered text updates it.
- **Edits keep the file's form (behaviour).** A SEARCH edit on a CRLF file writes CRLF. A line or symbol edit in a Markdown file keeps the code fences in its
  text (only a pair naming `markdown` or `md` is taken as the model's wrapping). A line edit keeps a byte order mark at the start of the file.
- **Delta `brief` (behaviour).** A kind or actor longer than `DeltaBudget::nameClip` is counted in `more` instead of written cut; overlap `path` and `by` are whole.
- **Project view over its budget (behaviour).** The allowance line is the view's last row (it followed the first file), and a view of names alone that cannot
  meet the maximum now says so.
- **`CanvasSource` (additive),** `sub0canvas/canvas_source.hpp`.
- **`renewClaim`** returns an error, where it crashed, when the given policy lacks the claim's mode.
- **Outline line ownership.** `OutlineNode` and `FoldScope` expose `wholeLines`; structured fold scopes may carry `wholeLines: true` when the provider certifies both boundary lines. Recompile consumers of these public structures; absent or false means the span is not certified for whole-line replacement.
- **CLI counts read whole (2026-12-12, behaviour).** `snapshot --history`/`--max-files`/`--max-file-bytes` and `history --max`/`--checkpoint` refuse a
  value that is not a whole non-negative number (`abc`, `8abc`, `-1`) with exit 2; they terminated on junk, read `8abc` as 8, and wrapped `-1`. No
  public symbol changes.
- **Names a command line is given (behaviour).** `snapshot` takes each PATHSPEC as a path, never a pattern (`a[1].cpp`, `*`), as the other commands do. A scope
  name part that ends in a dot or is a Windows device name (`con`, `nul.x`, `com1`) is refused. `review --limit` refuses a negative count.
- **Links are no working change (behaviour).** An added symbolic link is not listed among the uncommitted files, and one put in a document's place reads as its
  deletion ([GIT_SOURCE.md](GIT_SOURCE.md): a link is not a document).

## v0.5.0 breaking (what Sub0Squad changes when it takes the next tag)

v0.5.0 is a breaking tag for Sub0Squad. This is what changed since v0.4.0; Sub0Squad pinned v0.3.0 when it was tagged, so taking it also took v0.4.0's changes. Changes after v0.5.0 are in the untagged milestone entries linked above and in this page's later unreleased entries; nothing is kept for compatibility.

* **`[[nodiscard]]` on the public value-returning API (C++23 adoption B1/B2, 2026-11-24)**: `expireDue`, `emitBlockCarries`, `emitBlockCarry`, `addNote`, `registerSubscriptionReducers`, `registerViewReducers`, `QueryDocument::addRevision`,
  `StoreState::{create, addLink, removeLink}`, `ReducerRegistry::add`, `Store::{append, emit, putLayer, matches}` and `Workspace::sweep` now warn when the result is dropped, so a consumer built with `-Werror` fails until it uses the result or writes `(void)`.
  Sub0Squad's copy of the loop is the likely place (`(void)registerViewReducers(...)`, `(void)store.emit(...)`); a behaviour change there is none.
* **BREAKING: `std::expected` in place of `std::optional` plus an out-parameter (C++23 adoption D2, 2026-11-24)**: `applyEdits` (edits.hpp) was
  `std::optional<std::map<std::string, std::string>> applyEdits(const std::string& reply, std::map<std::string, std::string> files, const std::set<std::string>& allowed, std::string& error)`
  and is now `std::expected<std::map<std::string, std::string>, std::string> applyEdits(const std::string& reply, std::map<std::string, std::string> files, const std::set<std::string>& allowed)`:
  the refusal reason (the same text `error` held) is `result.error()`; drop the `std::string err;` argument and read `.error()` instead of `err`. The success value is unchanged. Nothing else changed: the
  name parsers (`parseState`, `parseTargetKind`, `parseDeltaForm`) and the lookups stay `std::optional` (absence is their only answer).
* **Item keys changed (C++23 adoption A0)**: `issues/<kind>/<hex>` item keys are now derived with the file's own fixed hash instead of `std::hash<std::string>`, so they are the same on every platform; a consumer that stored a key from an earlier build sees a different one.
* **Toolchain**: gcc 14 is the floor. `std::println` needs `<print>`, and MinGW gcc 16 links `stdc++exp` through `cmake/print_link.cmake` (included by the top-level and the consumer project).
* **Format (cleanup slice 5, writer side)**: Sub0Squad still calls the first-version `layeredJson` (cumulative events with `eventsFrom` 0, inline texts, `_` in revision file names); that call is gone, so Sub0Squad cannot build against the library until its PR lands. It moves to `SnapshotSpec` (per-turn events, texts by id, `%2F` names, a field-named spec) in its PR. The viewer reads only that shape: no inline texts, cumulative events, `_` file names, files without `revision`, `revisionId` and `textId`, or items without `id`. Sub0Squad's existing attempts open again only after its PR.
* **v0.5.0 breaking (cleanup slice 2, no replacement: nothing in the squad calls these; remove any use)**:
  * `Workspace::liveSessions()`.
  * `LineRange` and `ReadResult::marks` (`ReadResult::overlaid` and `labelled` say the same; the line numbers are in `labelled`).
  * `outlinersOf(paths)` (blocks.hpp).
  * `BlockIndex::textSource()` and `BlockIndex::indexedTextId(path)` (`setTextSource` stays).
  * `BlockIndex::eventLogNdjson(document)` and the snapshot bundle’s root `events.ndjson` sidecar. Read block events from the turn files in `eventsFrom` order, or from `BlockIndex::events()` in process.
  * `BlockIndex::json()`, `BlockIndex::json(eventsFrom)` and `BlockIndex::jsonFrom`: write a snapshot with `layeredJson(SnapshotSpec, index)`, which always carries `eventsFrom`.
  * `BlockIndex::writeJsonMembers`, `jsonSizeHint` and `writeEventJson` are private (`layeredJson` and the query's projection are the only callers).
  * `layeredJson(int turn, files, revisions, index, layers)` (the first-version overload: cumulative events, inline texts): write a `SnapshotSpec` (`turn`, `files`, `revisions`, `layers`) and call `layeredJson(spec, index)`; the spec writes per-turn events from `eventsFrom` and the texts once by content id.
  * `SnapshotSpec::textsById` (by id is the only form; `textsCarried` still says which texts earlier snapshots of the document carried), the `sub0canvas snapshot --texts` option, and the mock squad's `textsById` policy.
  * The hidden "issues" `layerMeta` default: a caller that wants the issues layer described sets `spec.layerMeta["issues"] = issuesLayerMeta()` (new, public); without it no `layerMeta` is written for the layer.
  * New: `revisionFileName(path, revision)`, `<path>.r<N>` with `%` as `%25` and `/` as `%2F`; Sub0Squad's `persistCanvas`, the restore in its `fork.cpp` and its portal's `revPath` replace their `/` to `_` mapping with it (the `_` names collided: `src/a_b.cpp` and `src_a/b.cpp`).
  * `splitLines(const std::string&)` in view.hpp (a private helper now; the library's own copy is `scan::splitLines`, lib/internal/scan.hpp).
  * The viewer's `src/model.js` no longer exports `resolveAnchor`, `blockText`, `jaccard` or `CARRIES`.
  * CMake options `SUB0CANVAS_BUILD_APP` (the command line builds when this is the top-level project), `SUB0CANVAS_PERF_GATE` (use Sub0Perf's `-DSUB0PERF_GIT_HOOKS=OFF`) and
    `SUB0CANVAS_BUILD_CONSUMER_TESTS` (`test_consumer_mock_squad` is always registered when `SUB0CANVAS_BUILD_TESTING` is on; label `full`).
  * The viewer's `itemKey` no longer matches an item without an `id` by kind and title.
  * `briefJson(delta, budget)` (view.hpp): `renderDelta` with `DeltaForm::brief` gives the same body.
  * `BlockIndex::setAnalysisCacheLimit` and `BlockIndexStats::analysisHits`: the opt-in analysis cache had no caller. A cache shared across clones is a later design (SCALE.md, A19).
