# Performance pass 2: a concurrent `serve` and parsing less

Brief for [Backbone performance acceptance](../BACKLOG.md#backbone-performance-acceptance), planned 2026-12-08. Deleted when the pass closes.

## What the code showed

* Through `serve` a fold document is at most 256 KiB and a fold request 1 MiB, so a slow request there is tens of milliseconds (a large fold, a working-tree
  `git status`, `view.open`). The 489 ms of pass 1 is the library row over the whole corpus. Overtaking still matters, and history and pull request lookups
  will need it.
* A fold after a file's open reuses its parse only by luck: `RecentParse` (`lib/src/treesitter_engine.hpp`) holds the last text and tree of one thread.
* The viewer sends a file's text back to be folded, although the server holds it.
* `thread_local` parsers are a Windows hazard once `serve` has threads (`lib/internal/json_util.hpp` records the MinGW crash at thread exit).
* Answers are matched by order in `tools/line-worker.mjs`. The client's `id` is not unique, so it cannot be used to match them.
* Not safe from two threads: `ServeHost`'s sessions, views, presence, claims and gate; per view `BrowseQuery`, `BrowseSession`, `GitSource`,
  `WorktreeTip`; evicting a view destroys it. Safe: `GitReader`, the language registry, the JSON parser pool.

## Design as built

**Concurrent answers.** `serve --workers N` ([QUERY.md](../QUERY.md#order-of-answers)). Answers are always tagged, so nothing is held back to restore
order. Two kinds of lane (each view's `query-1`, and one for all that changes state) are enough: only `query-1` reads through a view, views are held by
`shared_ptr`, and one mutex guards the session and view tables.

**Parsing less.** Parsers are pooled and the last four parsed texts are shared by every thread, so an open parses once and a fold after it not at all.
No `thread_local` in `lib/` or `app/`, and a check for it.

Not taken:
* A `fold` naming a `view` and a `path`: the shared parse already saves the parse, so it would save only re-sending at most 256 KiB over loopback, at the
  cost of a second fold request shape in the viewer, the provider and the protocol.
* The `git rev-parse HEAD` of each `edit`: it reports the commit the working tree is on now, which need not be the one the view pinned.
* A line cursor in `apply` (1.5 us of a served edit of 1 ms or more).

## Measured (2026-12-08, one machine, medians of 41)

| | before | after |
|---|---|---|
| `peers` sent just after a 62 ms fold | 62 ms (16 times idle) | 4.9 ms (1.13 times idle) |
| tree-sitter parses for `file`, `blocks` and a fold of one file | 3 or more | 1 |

## Left

An independent review of the concurrent paths, then move the lasting figures to [SCALE.md](../SCALE.md) and delete this brief.
