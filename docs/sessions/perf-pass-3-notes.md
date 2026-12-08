# Performance pass 3: notes

The record of pass 3 of [Backbone performance acceptance](../BACKLOG.md#backbone-performance-acceptance). Deleted when the pass closes. It started with an
independent re-measurement of passes 1 and 2 (an Opus review, 2026-12-08), which confirmed their walk, percentile, edit, region and layer figures, found
the served-file row no longer measuring a first open (fixed), and planned this pass.

## Taken

| level | journey | finding | rounds |
|---|---|---|---|
| code, function | browse, replay | C and C++ trees were walked up to three times for each outline, comparing type names at every node: over this repository's 954 text files fold targets 242 to 175 ms and the index update 243 to 179 ms (its 270 C and C++ files alone: 148 to 88 and 147 to 90 ms); outlines of 7170 files unchanged byte for byte | three |
| file or class | browse | the served-file row reused a held parse: more files than are held. A first open is 1.29 times one parse | |

## Left for the owner, with the reason

| target | measured | why not now |
|---|---|---|
| parse a changed file from its last tree | the largest cost found: 78% of a replay is parsing (0.8 of 1.03 s) | block ids must not depend on what was parsed before ([DECISIONS.md](../DECISIONS.md) section 9) |
| one projection for fold targets and blocks together | the second walk is about 90 ms of 1.17 s over this repository; outlining is 1.44 times the parse | changes every provider's interface for about 8% |
| edit by SEARCH, 7 times a copy of the file | 3.3 us | under a twentieth of any journey it is in |

## Against the first baseline

The full timing run after the three passes (2026-12-08, 5 rounds, load 0%) against the baseline recorded before them. Percentages are the gate's judged ones.

| rows | moved | from |
|---|---|---|
| `applyReply` 1, 10 and 50 ops | 97 to 98% faster | the log and canvas work of passes 1 and 2 |
| revive scan, 1e3, 1e4 and 1e5 lines | 87, 84 and 63% faster | matching blocks through sorted indexes (`b2d57b4`), before the passes |
| saved view stack, 64 layers | 74% faster | pass 1 |
| C++ outliner, Tree-sitter: warm view; cold and index | 31%; 13% faster | the projection walk, pass 3 |
| index cold build 1e3 and 1e5; history replay | 10 to 11% faster | pass 3's walk, pass 2's pooled parsers and `b2d57b4`, not separated |
| `foldRegions()`, fold view and region view, 1e5 C++ lines | 11 to 12% faster | pass 3 |
| marker read, 1e5 C++ lines in regions | 19% slower, then fixed (2.20 ms read alone, against 2.25) | pass 3's marker check took the reader's line test out of line |

The two pairs against hand-written scans, `foldRegions()` C++ and Python, read 9 and 8% closer to them, the Python one mostly because its scan got slower.
Judged percentages correct for the host's speed and for the two reference rows, which moved 3.9%; the raw gains are about 3 points smaller. Every other
row of that baseline was within its tolerance. The rows added during the passes have no earlier value to move from.

## Cells still answered weakly

* Follow a run: "nothing found" rests on absolute times (a refresh 114 us, a poll 1 us), with no reference row.
* Fold: real files outline at 1.3 to 1.8 times their parse; the benchmark rows use the synthetic corpus (1.14 C++, 1.22 Python).
* Tail latency and peak memory are reported for browsing only.
* The viewer is not timed (K0 has no browser to drive on this host), and the JSON, native and Wasm forms on its path were not compared.
