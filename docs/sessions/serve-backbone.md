# Follow-up session: one owner process behind the viewer, and what it carries

Backlog: item 1 (FD4, FD6, FD10, VC9, VC10). Design: [AUTHORING.md](../AUTHORING.md) sections 3 and 6, [VIEWS.md](../VIEWS.md) section 8,
[QUERY.md](../QUERY.md), [DECISIONS.md](../DECISIONS.md) section 5, Fabric's `CONTRACTS.md` section 7. Planned by an Opus agent, 2026-12-07.

## Goal

`sub0canvas serve` is the one process that owns a document, and everything else is its client:

```
browser ─▶ tools/serve.mjs ─▶ (JSON lines, stdio) ─▶ sub0canvas serve
           allowlist, token, Host/Origin, CSP        Store and Log, Git readers on threads, a Workspace over a Canvas
           POST /rpc, GET /events                    rebuilt from canvas.edit@1, presence, the command gate, receipts
```

The bridge only forwards (stdio is the worker's contract; HTTP is the bridge until Fabric W4's front replaces it). Requests are routed by `schema`:
`query-1`, `review-1`, `session-1`, `canvas-event-provider-1`, `saved-view-1`, all in the shared envelope. A lock keeps one owner per document;
`sub0canvas review` forwards to a running server, which it finds in a mode-0600 file in the user's state directory ([DECISIONS.md](../DECISIONS.md) section 2).

The session layer is already in the library and unhosted (`session.hpp`, `view.hpp`: stage and land against a base revision, quotas, `view.put@1`,
`PresenceProvider`). Build the final shape: do not extend the per-route workers, and delete what each step replaces. A step may break the viewer on its
branch; what merges is whole.

## Left

In this order. S1 is the foundation: pins and positions are in-process revision numbers today, so nothing durable can name them.

| # | step | the check that proves it |
|---|---|---|
| S0 | **Idempotent commands** in the envelope (`lib/src/envelope.*`): `requestId` of 16 to 64 `[A-Za-z0-9_-]`; the same actor, id and digest returns the first result with `replayed: true`; another digest is `request-id-reused`; a refusal records nothing. The digest is the content id of the canonical request without `id` and `requestId`. The clause is owed to Fabric's `CONTRACTS.md` | `test_envelope` |
| S1a | **Durable pins**: `Pin = {source: {kind: commit, worktree or publication, id}, texts: path to textId, frontier}`; a `Position` names the source id and the frontier | `test_views_sessions`: serialize, rebuild the Workspace from events, reopen, byte-identical reads |
| S1b | **`canvas.edit@1`** `{path, base: {source, textId}, ops, result: textId, request: {id, digest}, by}`, its reducer and `Canvas::replayEdits` (new `lib/src/canvas_events.cpp`) | `test_canvas_model`: replay gives the same canvas |
| S1c | **Pure provider commands** lifted from `app/scope_cli.cpp` into `lib/src/provider_commands.cpp`; `Store::cut(frontier)` (`gone` when covered events were discarded); `GitRefDocument` gains an incremental `refresh()` and keeps edit bodies reachable (`bodies/<textId>` in its batch trees) | `test_store`; `test_git_ref_log`: a body survives `git gc --prune=now` |
| S2 | **`serve`** (`app/serve.cpp`, `app/serve_host.*`), modes `--repo NAME --as person/<name>`, `--root DIR --scope S`, `--archive DIR`. Browsing is `session-1 open` and `view.open {paths, pin}`, then `query-1` with `view`. The page's providers merge into one over `/rpc`. **Delete** `tools/browse.mjs`, `event-provider.mjs`, `line-worker.mjs`, their routes and `/fold`, `/outline`, `/snapshot`, the `browse` stdin loop, the `SUB0CANVAS_*` server variables (they become arguments) and the `--snapshot` live mode | `test_serve` over stdio; the shell tests run against `serve --root` |
| S4 | **Commands (FD6)**: the manifest lists `{id, schema, op, class: answer, steer or spend, input, confirm: {title, show}, available}`. Steer and spend take `prepare` first, which returns `{confirmation, summary, expires}` bound to the session, request id, command and digest. A pure `lib/src/command_gate.cpp` holds class, confirmation, receipt and rate limit. Codes: `confirmation-required`, `confirmation-stale`, `request-id-reused`, `not-offered`, `capability`, `rate-limited`. The shell draws them (`src/commands.js`); a fixture spend command proves the path | `test_command_gate` (a restart still deduplicates), `test/commands.test.js` |
| S5a | **The worktree as a source**: `view.open {pin: "worktree"}` is the commit's tree overlaid with the worktree (`app/worktree_tip.cpp`); review anchors are placed against it, not `HEAD` | `test_browse_query` |
| S5b | **A typed edit (VC10)**: stage and land, store the blob, append `canvas.edit@1` to the actor's local, never-pushed store (the commit point), then write the file atomically only if it still holds the base; on start, finish or leave an interrupted write. `session-1 edit {requestId, confirmation, view, path, base: {textId}, ops: replaceLines or replaceText}` returns `{at, path, textId, rebased, event}`; non-overlapping edits rebase. Refusals: `stale-base`, `conflict`, `not-editable`, `ambiguous-address`, `not-found`, `out-of-scope`, `quota` | the [`comment-survives-edit` scenario](../AUTHORING.md#6-scripted-scenarios-the-tests-and-the-way-to-multi-user) over `serve --stdio` with a fixed clock and seed, from a generated fixture |
| S6 | **Live pins that last (FD4)**: `serve` is the persistent producer writer (`scope publish-source` forwards to it or goes). A pin is the base64url of `{v, scope, document, sequence, version, frontier}`; reopening checks retention and the frontier, else `gone` or `not-available` | pin live, append, restart, byte-compare |
| S7 | **Presence (FD10)**: a pure `lib/src/presence.cpp` table implementing `PresenceProvider`, entries with a time to live of at most 30 s, withdrawn with their session; peers are presence and live claims. `presence@1` is ephemeral: `Store::append` and `merge` refuse it. `session-1 presence` and `peers` | `test_views_sessions`, `test_store`, `test_serve` |
| S8 | **The saved-view catalog moves (VC9)**: `view.catalog@1` store events with a C++ reducer (`lib/src/view_catalog.cpp`), served with the envelope's `at` and `field` and `frontier-1` cursors; published heads in the shared store, drafts in the local one. **Delete** `tools/view-catalog.mjs` and the catalog half of `tools/saved-views.mjs` | `test_view_catalog`; the lab's node test over `/rpc` |

Each step updates the design page it changes, and lists a breaking public change in [INTEGRATION.md](../INTEGRATION.md).

## Done means

One process answers every request the viewer makes; the comment-survives-edit scenario passes on it; a restart loses no pin, edit or receipt; the
files listed for deletion are gone; the BACKLOG's item 1 and [viewer consolidation](viewer-consolidation.md) hold nothing from this table.

## Environment and constraints

The owner's standing rules (AGENTS.md). The library does no I/O: `serve` does. Spending commands exist only in Sub0Squad, whose adoption is parked, so
the gate is proved by a fixture. Presence needs no Fabric W4; delivery faster than polling does.
