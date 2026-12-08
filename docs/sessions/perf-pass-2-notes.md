# Performance pass 2: notes

The record of pass 2 of [Backbone performance acceptance](../BACKLOG.md#backbone-performance-acceptance). Deleted when the pass closes.

## Landed

Figures: [GIT_SOURCE.md](../GIT_SOURCE.md) and [SCALE.md](../SCALE.md) section 6.5.

| level | journey | finding |
|---|---|---|
| system | read a repository | a git process for each question: one held reader |
| system | any request behind a slow one | answered in turn: `serve --workers` |
| file or class | open and fold | parsed once an operation: pooled parsers and a shared recent parse |
| function | follow a run | the stream guard rescanned its text: it holds the last lines only (25.5 ms to 0.17 ms) |

Not taken:

* A `fold` naming a `view` and a `path`: the shared parse already saves the parse, so it would save only re-sending at most 256 KiB over loopback, at the
  cost of a second fold request shape in the viewer, the provider and the protocol.
* The `git rev-parse HEAD` of each `edit`: it reports the commit the working tree is on now, which need not be the one the view pinned.
* A line cursor in `apply`: 1.5 us of a served edit of 1 ms or more.

## Left before the pass closes

* From pass 1 ([SCALE.md](../SCALE.md) section 6.6): the line cursor in `apply` (ratio 14), 100 files by `revision:path` (3.5 times libgit2), and the
  tail latency and memory axes it did not report.
* A fresh measurement at the pass's starting commit and the table of every level against every journey; the cells above are the ones with findings.
* The rounds the bar asks of the three largest ratios. Each finding above was taken once and reviewed; none has had three measured rounds.
