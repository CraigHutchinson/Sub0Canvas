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
| function | edit by lines | every line of the file was found and counted: read only as far as the edit (5.9 us to 0.67 us, 14 to 1.6 times a copy; three rounds) |
| code | edit by SEARCH | newlines counted one byte at a time: many at once (9.4 us to 3.3 us, 20 to 7 times a copy; four rounds, two dropped) |

Not taken:

* 100 files by `revision:path`: 3.5 times libgit2, but 15.6 us a file against the 20 us of its reference, one blob from a reader left running.
* A `fold` naming a `view` and a `path`: the shared parse already saves the parse, so it would save only re-sending at most 256 KiB over loopback, at the
  cost of a second fold request shape in the viewer, the provider and the protocol.
* The `git rev-parse HEAD` of each `edit`: it reports the commit the working tree is on now, which need not be the one the view pinned.

## Left before the pass closes

* Tail latency and memory are reported for browsing ([SCALE.md](../SCALE.md) section 6.5), not for folding, editing, following a run or replay.
* The table of every level against every journey; the cells above are the ones with findings. The pass started from pass 1's closing readings, the same
  day, and took no fresh measurement of its own.
* Of the three largest ratios, the two edit ones have had their rounds. The third, a request held behind a slow one (16 times), reached 1.13 in its
  first, under the bar's threshold.
