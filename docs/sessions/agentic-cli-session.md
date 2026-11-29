# Agentic CLI session — working notes

The design and build of the Sub0Canvas agentic CLI: a self-tested command line that the agent drives to increment the project itself. This file is the working log for the session (AGENTS.md, standing rule): work done, issues faced, improvement areas. It is deleted at close; the evidence moves to RESUME.md / BACKLOG.md / the design docs in the same change.

## Mission and scope (owner-approved 2026-11-25)

- **Scope: full** — the CLI, the git-ref log backend (A17), and the V2 slice (the agent's inbox: inbox/reply/state + acknowledge).
- **Commands: full surface** — `inbox`, `reply`, `state`, `acknowledge`, `subscribe`, `comment`.
- **Dogfood: on this repository now** — the acceptance scenario (a review round of AUTHORING.md section 1) is recorded as a scenario in a LATER session, not this one.
- **Backend: the git-ref log backend NOW** (A17) — `refs/sub0canvas/<document>/<writer>` (shared, synced by fetch/push) and `refs/sub0canvas-local/<document>/<writer>` (private, never pushed).

## Design plan

1. **GitRefLog** (`app/git_ref_log.{hpp,cpp}`) — one append-only segment per writer, blob-backed. Content = the `canvas-events-1` format: a header line (`{"schema":"canvas-events-1","document":"<document>","producers":{"<tool>":"<version>"}}`) followed by one `eventJson` per line, byte-identical to what `FileLog` writes. Written via `git hash-object -w --stdin` + `git update-ref` (one process per append, reusing `runGit`). Private refs under `refs/sub0canvas-local/...` are never pushed (documented; no push logic yet). Shared refs are never in branches or the working tree. One writer per **segment** (per ref) — the store reads many.
2. **Lock file** (`.git/sub0canvas/write.lock`) — `O_CREAT|O_EXCL`, held for the process lifetime of a mutating command, removed on exit. Read-only `inbox` never locks.
3. **CLI commands** (`app/agent_cli.{hpp,cpp}`) — dispatched from `sub0canvas.cpp` like `history`. Output JSON to stdout (the acceptance loop's "answers it gives an agent"); errors to stderr; exit code 2 on usage/logic errors.
   - `subscribe --id <id> --owner <actor> [--query <json>] [--local]` → subscription event in the store
   - `comment --layer review --title <t> --body <b> --anchor <block:path:line> --as <actor> [--local]` → review-layer item
   - `reply --to <key> --body <b> --as <actor> [--local]` → new review item linked `repliesTo`
   - `state --item <key> --state <open|held|done|verified|dropped> [--reason <r>] --as <actor> [--local]`
   - `acknowledge --id <id> [--position <n>] --as <actor> [--local]`
   - `inbox --id <id> [--as <actor>] [--local]` — items, events, upTo
   - `--doc <name>` selects the document (default: repo basename); `--local` selects the private ref.
   - `--as` on a mutating command defaults to `agent/cli` (the agent acts as `agent/<name>`); `--as` is required for `state`/`reply`? — see Design notes.
4. **Self-tests** (ctest, smoke label) — `test_git_ref_log` (temp repo: write, read back, since, size, private-ref path) and `test_agent_cli` (subscribe → comment → reply → state → acknowledge → inbox over a temp repo).
5. **Dogfood** — on this repository: subscribe to the review layer, comment, reply, state, acknowledge, inbox, through the CLI against the shared ref. Log results here.

## Log

### 2026-11-25 — kickoff
- Read the project: README, RESUME, BACKLOG, summary, AUTHORING, store/inbox/event/file_log/git_source/history/doc_driver, DECISIONS §2, sessions README.
- Found (design critique): `history.cpp` and `sub0canvas.cpp` each copy their own `eprintln`/`fail` — a shared helper belongs in `app/`.
- Found (design critique): the review layer (comments, actors `person/<name>` / `agent/<name>`, states open/done/verified/dropped) is a design in AUTHORING.md §4 that has no implementation — the CLI is its first consumer.
- Found (design critique): no `sub0canvas serve` process exists — the CLI talks to the log directly and locks (AUTHORING.md §3).

## Issues faced

(none yet)

## Improvement areas (logged, not fixed)

- `history.cpp`/`sub0canvas.cpp`: duplicated `eprintln`/`fail` helpers — hoist into a shared `app/cli_util.hpp`.
- `FileLog` uses `offsets_` (byte offsets) to slice `since()`; a blob-backed `GitRefLog` cannot use byte offsets — slice by event index. Same contract, different mechanism.
- `GitRefLog` is new code for a pattern only `FileLog` proves — keep the format helpers shared and tested.
- No `sub0canvas serve` yet: the CLI runs as a standalone process that locks the document and opens the log directly (AUTHORING.md §3).
