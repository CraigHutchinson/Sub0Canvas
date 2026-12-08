# Performance pass 3: notes

The record of pass 3 of [Backbone performance acceptance](../BACKLOG.md#backbone-performance-acceptance). Deleted when the pass closes. It started with an
independent re-measurement of passes 1 and 2 (an Opus review, 2026-12-08), which confirmed their walk, percentile, edit, region and layer figures, found
the served-file row no longer measuring a first open (fixed), and planned this pass.

## Taken

| level | journey | finding | rounds |
|---|---|---|---|
| code, function | browse, replay | C and C++ trees were walked up to three times for each outline, comparing type names at every node: fold targets 148 to 88 ms and the index update 147 to 90 ms over 270 files; outlines of 7158 files unchanged byte for byte | three |
| file or class | browse | the served-file row reused a held parse: more files than are held. A first open is 1.29 times one parse | |

## Left for the owner, with the reason

| target | measured | why not now |
|---|---|---|
| parse a changed file from its last tree | the largest cost found: 74% of a replay is parsing | block ids must not depend on what was parsed before ([DECISIONS.md](../DECISIONS.md) section 9) |
| one projection for fold targets and blocks together | the second walk is about 90 ms of 1.19 s over this repository; outlining is 1.44 times the parse | changes every provider's interface for at most 7% |
| edit by SEARCH, 7 times a copy of the file | 3.3 us | under a twentieth of any journey it is in |

## Cells still answered weakly

* Follow a run: "nothing found" rests on absolute times (a refresh 114 us, a poll 1 us), with no reference row.
* Fold: real files outline at 1.3 to 1.8 times their parse; the benchmark rows use the synthetic corpus (1.23).
* Tail latency and peak memory are reported for browsing only.
* The viewer is not timed (K0 has no browser to drive on this host), and the JSON, native and Wasm forms on its path were not compared.
