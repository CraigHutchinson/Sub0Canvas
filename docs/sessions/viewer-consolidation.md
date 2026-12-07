# Follow-up session: one Canvas viewer over one lazy backend contract

Backlog: [One viewer](../BACKLOG.md#one-viewer-the-critical-path-of-item-1) (steps VC2 to VC10), part of item 1. Design: [AUTHORING.md](../AUTHORING.md) sections 3 and 3.1, [QUERY.md](../QUERY.md),
[DECISIONS.md](../DECISIONS.md) section 5 and the transport row of section 9, the [front-door brief](canvas-front-door.md).

## Goal

The Canvas shell (`index.html`, `src/view.js`, `src/provider.js`) becomes the only Web viewer. It must open a large repository lazily, host folding and
accept edits through pluggable providers. Today it loads only whole documents. Its provider's `document` op returns a full `{path, text}` snapshot
(`src/provider.js` `createHttpProvider`), and `src/model.js` loads whole `turn-N.json` snapshots. The scalable source, the pinned Git browse session
(`/browse/*` over `BrowseSession`), serves only `git-browser.html` and the desktop viewers. Do not add a second viewer or keep a compatibility path.
Each step removes what it replaces ([AGENTS.md](../../AGENTS.md), "Keep a clean ship").

Motivating numbers, from the private monorepo (467k files, anonymised): every `/browse` op took about 250 ms regardless of target. A 6-turn
`/snapshot` of one folder of about 120 files took 34 s. `/snapshot` has no server timeout or size cap; it is bounded only by
`--max-files 150`, `--max-file-bytes 200000` and `--history 8`. The page's bundle fetch has no timeout or cap either. The 30 s timeout and the
64 MiB cap belong to `/outline`. With the [interactivity budgets](../AUTHORING.md#32-interactivity-budgets-the-viewers-kpis), 250 ms per op
allows at most about three serial ops before the first view. Whether the cost is Git CLI process start or session work is not yet measured.

## Left

Sizes: small (Haiku-class), medium (Sonnet-class). Each step is one session and one change. Write each behavioural test and see it fail before
the change. VC2, VC3 and the decision half of VC9 are independent. **VC4 to VC8 are the critical path, in order.** VC10 needs VC7 and
the front door's FD6.

| # | step | size | the check that proves it |
|---|---|---|---|
| VC2 | **Server hygiene** in `tools/`: remove `createHttpProvider().command`, which has no caller and no server op (`app/scope_cli.cpp` lists six ops). Use one validator for repo, rev and paths: `snapshot()` checks only `..` and indexes the alias table without `Object.hasOwn`. Use one spawn-and-collect helper with explicit limits; `outline()` and `local-json.mjs` `invoke()` are two copies with different limits. Add an `Origin` check to `/browse/session`. Correct the route list in `tools/serve.mjs`'s header | small | new `test/git-outline.test.js` cases: a cross-origin `POST /browse/session` is refused; `/snapshot` refuses `repo=constructor` and absolute paths; `npm test` |
| VC3 | **Move the fold sample** `vscode-canvas-proof.html` to `fixtures/samples/` (a fold input, not a page) | small | `test/vscode-fold.test.js` passes; no reference at the root; [rollout brief](treesitter-language-rollout.md) D4 updated |
| VC4 | **Decide the one contract** (Opus-reviewed DECISIONS row). Browse speaks the `query-1` `tree`, `file` and `blocks` operations, with name cursors and `textId`, under the Fabric request envelope. Settle how `canvas-event-provider-1` and `saved-view-1` converge on it | medium | DECISIONS.md section 5 row; a QUERY.md section for the Git-backed source; backlog item 17c rewritten to point at it |
| VC5 | **Browse in that contract** (`app/browse.cpp`, `tools/browse.mjs`). The desktop viewers keep the typed C++ API | medium | golden request and reply vectors; `test_browse`, `test/git-outline.test.js`, `python/tests/test_browse.py` |
| VC6 | **A lazy document in the shell**: paged `tree`, `file` and `blocks` ops in the provider contract; `createBrowseProvider` in `src/provider.js`; a `model.js` document whose texts load on demand by content id ([AUTHORING.md](../AUTHORING.md) 3.1, "Content is sent once") | medium | `test/view-shell.test.js`: a fixture lazy provider paints the tree with zero file reads, opening a file costs one read, and reopening the same `textId` costs none. Can start on the fixture after VC4 |
| VC7 | **`index.html?repo=&rev=`** on that provider, with folding of the open file through `fold --request`. Retarget `tools/k0/git-walk.mjs` and `wasm/browser.mjs --walk` to the shell. Move the Git browser's `prefetch`, `trace` and captured-response replay hooks into a provider wrapper | medium | the walk at a pinned Sub0Canvas commit matches the Git browser's path set and block counts. On the private monorepo, record first paint and per-action p95 for the CLI and libgit2 arms (anonymised) |
| VC8 | **Remove** `git-browser.html` and `src/git-browser.mjs`. Update [GIT_SOURCE.md](../GIT_SOURCE.md), README and AGENTS.md. List the removed names in `tools/check_one_account.cmake`. Land in the same series as VC7 | small | `check_one_account`; `git grep git-browser` finds only history; the walk still passes |
| VC9 | **Fold-lab convergence**: the shell's code pane gains a folding mode over the lab's row model (`src/fold-lab-rows.mjs`, `fold-lab-actions.mjs`). The lab page becomes a sample host. Separately, take an Opus-reviewed decision on the saved-view catalog's store: today `tools/view-catalog.mjs` is a JavaScript log with HMAC cursors, outside C++ and Fabric | medium | `test/fold-lab.test.js` scenarios pass against the shell host; a DECISIONS row for the catalog |
| VC10 | **Edit seam before V3**: one edit as a typed command through the provider (FD6's envelope), bound to the pinned base revision and refused when stale. Run the [`comment-survives-edit` scenario](../AUTHORING.md#6-scripted-scenarios-the-tests-and-the-way-to-multi-user) on the lazy provider | medium | the scenario passes; a stale-base edit returns a structured refusal |

### Remove, merge, keep, build

* **Remove**:
  * `git-browser.html`, `src/git-browser.mjs` and `window.S0GitBrowser` (VC8), after VC7 moves the walks and hooks.
  * `createHttpProvider().command` (VC2). FD6 adds a command op when it exists.
  * README no longer points at `?bundle=/snapshot` for viewing a repository. `/snapshot` stays as the offline export.
  * Later, the `/outline` route. Remove it once [NATIVE_PROTOCOL.md](../NATIVE_PROTOCOL.md)'s live-delivery comparison has run or been closed. Until then, its only clients are `wasm/browser.mjs` and its test.
* **Merge**:
  * The browse JSONL into `query-1` (VC4 and VC5). The ops are the same; the cursor (numeric offset against last name) and the envelope differ.
  * The native workers behind `tools/serve.mjs` (`browse`, `scope provider`, `fold --request`, `view`, `snapshot`, `history`) into one worker speaking the shared envelope. This is the first cut of `sub0canvas serve` (AUTHORING.md section 3).
  * The server's duplicate reply, spawn and validation helpers (VC2).
  * The lab's folding UI into the shell (VC9).
  * The saved-view catalog into the C++ and Fabric store (decision in VC9).
* **Keep as sample, lab or test**:
  * `fold-lab.html` and `fixtures/fold-lab/` stay a lab until VC9.
  * `wasm/outline.html` stays an opt-in experiment.
  * `?extension=fixture`, `fixtures/front-door/`, `fixtures/demo.js`.
  * The K0 and walk harnesses, retargeted to the shell.
  * The Qt and Python viewers, owner-wanted clients of the typed browse API that share its contract suite ([desktop brief](desktop-viewers.md)).
* **Build**:
  * A lazy source in the shell (VC6) and its entry point (VC7).
  * One native worker.
  * An `Origin` check, plus the per-session token AUTHORING.md section 3 asks for, on every route that starts a process or changes state.

### Risks to live editing

* **Pinned source against tip events.** A browse session pins one commit. The event provider follows a frontier, and FD11 resolves anchors against the exact
  publication. Every lazy file read must carry its publication identity, or anchors from later writes are placed on the wrong text.
* **Committed-only source.** `GitSource` reads commits, and edits live in the worktree. `FilesystemSource` serves only `fold`. The worktree as a last
  turn is [V0](v0-worktree-snapshot.md) (backlog item 8).
* **No single writer.** Up to 8 browse workers, one provider worker and per-request `fold`, `view` and `snapshot` processes each open the repository.
  The backlog records an inferred race in `GitSource`'s cached const `read`.
* **Whole-document refresh.** `createProviderReader` refetches a document's whole entries when its sequence changes, so one edit costs a full snapshot.
* **Polling.** The shell polls every second; the 50 ms budget for another actor's event needs the event channel (R-PIN-8, Fabric W4).
* **Contracts outside Fabric.** `canvas-event-provider-1`, the browse JSONL and `saved-view-1` are defined here. Each is a migration owed to Sub0Fabric.
* **Browse cost at scale.** At about 250 ms per op, two serial ops breach a click budget. Measure the libgit2 arm and prefetch there before the lazy shell
  becomes the default.

## Done means

`index.html?repo=<alias>&rev=<rev>` opens any named repository lazily, folds the open file, and passes the Git walk. `git-browser.html` is gone.
Browse, the shell's provider and the desktop viewers share one contract and its vectors. A typed edit command against a pinned base passes the
`comment-survives-edit` scenario. The private monorepo's anonymised timings are recorded in [GIT_SOURCE.md](../GIT_SOURCE.md).

## Environment and constraints

[AGENTS.md](../../AGENTS.md) ("Rules"). No dependencies and no build step in the viewer. The library core does no I/O. The store's rules have one
implementation, in C++. Contracts shared across repositories change in Sub0Fabric first. The repository is public: describe the private monorepo by
numbers only. Port 8765 may be held by another local session; tests pick a free port.
