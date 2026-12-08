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

## Design

**Concurrent answers.** One thread reads; a fixed pool of at most four workers answers. A request is queued by what it names (a view, a session, the host,
an event source, the catalog); a fold that names no view is queued nowhere. One queue runs in order, and a worker takes only what can run now. Views are
held by `shared_ptr`. With `--tagged` each answer line is `<n> <json>`, written when ready; without it answers stay in request order. At most 64 queued
requests and 16 MiB queued.

**Parsing less.** `Languages::outlines(path, text, policy)` gives the fold targets and the identity outline from one parse; parsers are pooled and the
per-thread cache goes. `BrowseFile` keeps its fold targets, and a `fold` naming a `view` and a `path` folds the kept file with no text sent and no parse.
No parse tree is kept. Worst case 32 MiB of kept files, judged by a live-heap metric.

Rejected: several `serve` processes (presence and limits are one process's), asynchronous I/O on one thread (parsing is CPU-bound), a thread per request,
a lock per object, matching answers by client `id`, a cache of trees, incremental re-parsing before the history design.

## Slices, each landing with tests

1. The loop of `app/serve.cpp` becomes `serveLoop(in, out, host)`; the rows below and a parse counter.
2. The one-parse `outlines` and pooled parsers; no `thread_local` in the engine, and a check for it. Block ids unchanged.
3. Fold by `view` and `path`, with `src/view.js`, `src/provider.js` and QUERY.md. Same output as by text, with no parse.
4. `ServeHost::handle` splits into routing (queue and job); views held by `shared_ptr`; still serial.
5. The workers, the limits, answers held back into order; a thread-sanitizer test of a slow fold with quick `peers` on another queue.
6. `--tagged` in the bridge (`line-worker.mjs`, `rpc.mjs`, `saved-views.mjs`); QUERY.md's "answered one at a time, in order" rewritten.
7. Found on the way: each `edit` starts `git rev-parse HEAD` though the view holds it; `GitSource::commands_` grows for as long as a view lives (keep a
   count, and the list only for `history`).

## Measures

* A quick request (`peers`) while a slow one runs, against the same request on an idle server: at most 1.5.
* Parses per opened file: 1. Parses per fold after the open: 0. A served fold of 3000 lines by reference against planning alone.

Not taken: a line cursor in `apply` (1.5 us of a served edit of 1 ms or more); one walk for both outlines is done only inside slice 2.
