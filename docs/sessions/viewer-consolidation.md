# Follow-up session: one Canvas viewer over one lazy backend contract

Backlog: [One viewer](../BACKLOG.md#one-viewer-what-is-left-of-item-1s-viewer-work) (steps VC9 and VC10), part of item 1. Design: [AUTHORING.md](../AUTHORING.md) sections 3 and 3.1, [QUERY.md](../QUERY.md),
[DECISIONS.md](../DECISIONS.md) section 5 and the transport row of section 9, the [front-door brief](canvas-front-door.md).

## Goal

The Canvas shell (`index.html`, `src/view.js`, `src/provider.js`) is the only Web viewer, and it reads a repository on demand
(`index.html?repo=`, `createBrowseProvider`, [QUERY.md](../QUERY.md#10-the-git-backed-source)). Left: it must host the lab's folding and accept edits
through pluggable providers. Do not add a second viewer or keep a compatibility path. Each step removes what it replaces
([AGENTS.md](../../AGENTS.md), "Keep a clean ship").

Motivating numbers, from the private monorepo (467k files, anonymised), before the shell read it lazily: every `/browse` op took about 250 ms
regardless of target, and a 6-turn `/snapshot` of one folder of about 120 files took 34 s. With the
[interactivity budgets](../AUTHORING.md#32-interactivity-budgets-the-viewers-kpis), 250 ms per op allows at most about three serial ops before the
first view. Whether the cost is Git CLI process start or session work is not yet measured.

## Left

Sizes: small (Haiku-class), medium (Sonnet-class). Each step is one session and one change. Write each behavioural test and see it fail before
the change. VC9 is independent. VC10 needs the front door's FD6.

| # | step | size | the check that proves it |
|---|---|---|---|
| VC9 | **The saved-view catalog's store** (the folding half is built: the shell and the lab draw `src/fold-model.js`): have the [provisional choice](../DECISIONS.md#provisional-choices-open-for-reassessment) reviewed by Opus, as asked, and act on it. Today `tools/view-catalog.mjs` is a JavaScript log with HMAC cursors, outside C++ and Fabric | small | the DECISIONS row is reviewed |
| VC10 | **Edit seam before V3**: one edit as a typed command through the provider (FD6's envelope), bound to the pinned base revision and refused when stale. Run the [`comment-survives-edit` scenario](../AUTHORING.md#6-scripted-scenarios-the-tests-and-the-way-to-multi-user) on the lazy provider | medium | the scenario passes; a stale-base edit returns a structured refusal |

### Remove, merge, keep, build

* **Remove**:
  * README no longer points at `?bundle=/snapshot` for viewing a repository. `/snapshot` stays as the offline export.
  * Later, the `/outline` route. Remove it once [NATIVE_PROTOCOL.md](../NATIVE_PROTOCOL.md)'s live-delivery comparison has run or been closed. Until then, its only clients are `wasm/browser.mjs` and its test.
* **Merge**:
  * The native workers behind `tools/serve.mjs` (`browse`, `scope provider`, `fold --request`, `view`, `snapshot`, `history`) into one worker speaking the shared envelope. This is the first cut of `sub0canvas serve` (AUTHORING.md section 3).
  * The saved-view catalog into the C++ and Fabric store (when the [provisional choice](../DECISIONS.md#provisional-choices-open-for-reassessment) says so; VC9).
* **Keep as sample, lab or test**:
  * `fold-lab.html` and `fixtures/fold-lab/` stay a lab: the shell has the folding, the lab keeps the saved views, targets, budget and raw commands.
  * `wasm/outline.html` stays an opt-in experiment.
  * `?extension=fixture`, `fixtures/front-door/`, `fixtures/demo.js`.
  * The K0 and walk harnesses.
  * The Qt and Python viewers, owner-wanted clients of the typed browse API that share its contract suite ([desktop brief](desktop-viewers.md)).
* **Build**:
  * One native worker.
  * An `Origin` check, plus the per-session token AUTHORING.md section 3 asks for, on every route that starts a process or changes state.

### Risks to live editing

* **Pinned source against tip events.** A browse session pins one commit. The event provider follows a frontier, and FD11 resolves anchors against the exact
  publication. Every lazy file read must carry its publication identity, or anchors from later writes are placed on the wrong text.
* **Committed-only source.** `GitSource` reads commits, and edits live in the worktree. `FilesystemSource` serves only `fold`. The worktree as a last
  turn is [V0](v0-worktree-snapshot.md) (backlog item 8).
* **No single writer.** Up to 8 browse workers, one provider worker and per-request `fold`, `view` and `snapshot` processes each open the repository.
  A `GitSource` answers one thread at a time, so a worker that serves requests concurrently opens one per thread.
* **Whole-document refresh.** `createProviderReader` refetches a document's whole entries when its sequence changes, so one edit costs a full snapshot.
* **Polling.** The shell polls every second; the 50 ms budget for another actor's event needs the event channel (R-PIN-8, Fabric W4).
* **Contracts outside Fabric.** `canvas-event-provider-1` and `saved-view-1` are defined here. Each is a migration owed to Sub0Fabric.
* **Browse cost at scale.** At about 250 ms per op, two serial ops breach a click budget, and opening a file is two (`file`, then `blocks`). Measure the
  CLI and libgit2 arms and prefetch on the private monorepo.

## Done means

The shell's folding mode replaces the lab's page as the product's folding. A typed edit command against a pinned base passes the
`comment-survives-edit` scenario. The private monorepo's anonymised timings are recorded in [GIT_SOURCE.md](../GIT_SOURCE.md).

## Environment and constraints

[AGENTS.md](../../AGENTS.md) ("Rules"). No dependencies and no build step in the viewer. The library core does no I/O. The store's rules have one
implementation, in C++. Contracts shared across repositories change in Sub0Fabric first. The repository is public: describe the private monorepo by
numbers only. Port 8765 may be held by another local session; tests pick a free port.
