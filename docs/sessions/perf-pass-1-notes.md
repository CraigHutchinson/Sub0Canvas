# Performance pass 1: working notes

Backlog: [Backbone performance acceptance](../BACKLOG.md#backbone-performance-acceptance). Deleted at the pass's close, after what survives has moved to
SCALE.md. Host: the platform of `perf/baselines/linux-x64-amd-ryzen-9-8945hx-with-radeon-graphics-32t.json`, g++ 15.2.0, Release.

## Candidate targets

From the review of 2026-12-08, not yet all measured: whole-canvas copy per reply; the stream guard; one git process per file and `git status` per request; the
JSON writer; outlining against the parser alone; the checkpoint copy in history; viewer render; `serve` answering one request at a time. The first baseline adds
one: `foldRegions` over the 1e5 corpus is about 600 times the hand-written scan. Not viable: against the parser alone it is 1.23 (C++, 416 ms of which 338 ms is
the parse) and 1.17 (Python), so the 600 is the cost of parsing rather than scanning. Parsing less (incrementally, or not at all) is a system question for pass 2.

## 1. applyReply as history grows

Reference: a copy of the edited file (an accepted edit keeps whole revisions). Level: file or class (the canvas copies itself to be all or nothing).

| round | change | 10 revisions | ratio | 1000 revisions | ratio |
|---|---|---:|---:|---:|---:|
| 0 | as found: `applyReply` applies to a copy of the canvas | 80.4 us | 194 | 2,817 us | 6,700 |
| 1 | apply in place, rewind on a refusal (`CanvasTrial`) | 74.9 us | 181 | 76.8 us | 183 |
| 2 | splice byte ranges instead of splitting the file into strings | 5.9 us | 14 | 7.8 us | 19 |

| 3 | copy only the files a reply edits; no log scan for an edit of the current text | 5.9 us | 14 | 6.0 us | 14 |

Reference rows: 415 ns and 420 ns. Round 3 also closed what grew with the canvas's width (1000 files): a line edit 144 us to 6.2 us (ratio 308 to 13), a SEARCH
edit 406 us to 9.6 us (861 to 20).

Left, ratio about 14 whatever the history and width: `apply` finds every line of the file before it looks at the edit. A line cursor that goes only as far as
the edit is the change to make. For pass 2.

## 2. The server on a working tree

Level: system. Journey: a viewer reading and being polled. Reference: git's own answer to the one question (`git status` of one path, 10.5 ms on this volume,
a FUSE mount; `for-each-ref`, about 1.5 ms on ext4). Measured through `sub0canvas serve`, medians.

| round | change | file request | ratio | view.open | root listing | presence poll, 300 events |
|---|---|---:|---:|---:|---:|---:|
| 0 | as found: a whole-tree status per request, the review log replayed per poll | 74 ms | 7.0 | 144 ms | 82 ms | 37 ms |
| 1 | one `git status` of what the request names, `HEAD` from it, committed listings kept | 12.8 ms | 1.2 | 27 ms | 74 ms | 37 ms |
| 2 | the server keeps its reader of the review log | 12.8 ms | 1.2 | 27 ms | 74 ms | 3.6 ms |
| 3 | one `for-each-ref` for both stores | 12.8 ms | 1.2 | 27 ms | 74 ms | 1.7 ms |

What is left is the git process itself, which is the libgit2 question (3 below).

## 3. The git backends

Rows `git ...` of `Sub0Canvas_Bench`, both backends with the `libgit2` preset. One change: libgit2 no longer re-hashes what it reads (read 100 files
1.06 ms to 0.43 ms, one file 3.4 us to 2.3 us). Both backends stay; the table and the reasons are in [GIT_SOURCE.md](../GIT_SOURCE.md#both-backends-stay-2026-12-08).

## 4. Opening a file in the viewer

Level: system. Journey: a viewer opens a file it has not shown. Reference: one tree-sitter parse of the file (13.7 ms for 3,000 lines of C++). Rows
`git served file of 3000 lines ...`; the two files alternate, so no reading is of the text read last.

| round | change | `fileAt()`, CLI | ratio |
|---|---|---:|---:|
| 0 | as found: the index's outline and the fold targets each parse the file | 39.2 ms | 2.84 |
| 1 | the targets are read first and keep their tree; the index's outline takes it and keeps none | 23.4 ms | 1.72 |
| 2 | git is started without a shell (one blob read 1.52 ms to 1.11 ms) | 22.1 ms | 1.63 |
| 3 | a committed blob is not hashed again for its content id | 21.9 ms | 1.61 |

Rounds 2 and 3 were read pinned to one core (`taskset`), where round 1 is 22.5 ms. Unpinned, round 2 reads 2 ms slower on this row alone: without a shell
the scheduler more often moves the parse to a cold core. Every other `git ... cli` row is faster unpinned too, mostly by 0.3 to 0.45 ms.

Round 1 first let the index's outline keep its tree too; the metric `index cold 1e5: live heap bytes` caught the retained file.

Left for pass 2: the two outlines walk the tree twice (1.8 ms each, 1.1 ms of it the bare walk of 26,000 nodes), so one walk answering both would save
about 5% and changes every provider's interface. The rest above the parse is the git process, which libgit2 avoids.

## 5. Stacking saved layers

Level: file or class. Journey: opening a saved view of many layers. Reference: sort every span's two ends and make one pass, producing the same spans (row
`saved view stack, hand-written ...`, 1.29 ms when written). 64 layers and 8192 spans:

| round | change | `stackViewSpans()` | ratio |
|---|---|---:|---:|
| 0 | as found: every comparison of the sort compares three strings of two file keys | 5.5 ms | 4.3 |
| 1 | the files are numbered once; boundaries compare by number | 1.93 ms | 1.5 |
| 2 | the open priorities in an array with a mark of the highest, for the tree of them | 1.91 ms | 1.5 |
| 3 | one integer key a boundary, a byte for its level | 1.46 ms | 1.1 |

What is left is mostly the answer itself: each output span copies its file's three strings, which the interface asks for. The ratios
are against the first reading of the reference; in the build after round 3 the same reference reads 1.8 ms, so the function is at or under it either way.

## 6. The stream guard

Level: function. Journey: a reply arriving in pieces, judged after each. Reference: counting the newlines of each 64 B piece (3.86 us for 1000 lines). The
reference is a floor only: the guard keeps the lines to roll a loop back. Row `stream guard ... RunawayGuard`.

| round | change | 1000 lines | ratio |
|---|---|---:|---:|
| 0 | as found: every call splits and judges the whole reply again (678 lines: 25.5 ms) | - | - |
| 1 | `RunawayGuard` and `EditOverrunGuard` keep what each rule needs (678 lines: 0.17 ms) | 276 us | 72 |
| 2 | a line is trimmed as a view | 243 us | 63 |
| 3 | each line's text held once and numbered; the cycle rule compares numbers | 213 us | 55 |
| 4 | only the 128 last lines are held, not every line of the reply (memory, from the review) | 212 us | 55 |

Left, about 0.2 us a line of a reply that takes seconds to arrive, so not worked further: splitting the lines and the cycle rule are most of it. The mock
squad's loop takes its replies through the guards; Sub0Squad's still judges the whole reply at every piece (parked, INTEGRATION.md).

## References of this host

Rows `roofline ...` and `git kept-open reader ...`: copying 64 MiB 4.4 ms (15 GB/s), searching it for a byte 1.3 ms (53 GB/s), a 1 KiB message each way over
loopback 11 us, one blob from a `git cat-file --batch` left running 13 us.
An update: a poll that finds one new event answers in 658 B, of which the event itself is 382 B (metrics `query viewer store poll, one new event: ...`),
a ratio of 1.7; the rest is the envelope and the frontier, which a reader needs to ask again: nothing to work.

## 7. A git process for every question

Level: system. Journey: browsing a repository (each folder and each file was a git process). Reference: one blob from a `git cat-file --batch` left running.

| round | change | one blob | ratio | list a folder | 100 files | a new source's first question |
|---|---|---:|---:|---:|---:|---:|
| 0 | as found: a process a question | 1,120 us | 55 | 1,080 us | 4.48 ms | 1.03 ms |
| 1 | one reader per source answers blobs, folders and names (`app/git_reader.hpp`) | 24 us | 1.2 | 15 us | 1.55 ms | 2.76 ms |
| 2 | the first question is a process of its own; the reader starts with the second | 25 us | 1.2 | 15 us | 1.56 ms | 1.07 ms |
| 3 | the 64 KiB read buffer is not cleared before each read | 24 us | 1.2 | 15 us | 1.56 ms | 1.07 ms |

The reference reads 20 us. A served file of 3000 lines went from 22.1 ms to 20.4 ms, the same as libgit2. Left: 100 files by `revision:path` take three
and a half times libgit2, which is git resolving each path.

## Level against journey

Readings of every `Sub0Canvas_Bench` row on this host, one run each. **Open** marks a cell the pass has not answered. `perf` cannot sample here
(`perf_event_paranoid` is 4), so the code level comes from a `-pg` build and `gprof`, whose samples include each run's fixtures: only a workload far larger
than them can be read. A row soaked for 20 s (`--soak`) makes the fixtures small. The viewer in a browser is not timed: K0 needs a Chromium and none is installed.

| journey | level | finding, or what was looked at |
|---|---|---|
| browse | helicopter | a first open parsed the file twice (fixed, section 4) |
| browse | system | a git process per question, about 55 times a reader kept running (fixed, section 7) |
| browse | file or class | `serve` reads one line and answers it before the next (`app/serve.cpp`), so a slow request held the quick ones (fixed, [pass 2](perf-pass-2-notes.md)) |
| browse | function | outlining is 1.2 times the parse; one walk for both outlines would save about 5% (left for pass 2) |
| browse | code | the grammar's lexer (`ts_lex`, `ts_lex_keywords`) is 31% of a served file; grammars are already built `-O3` |
| fold | helicopter | every fold view parses again: planning 1e5 pinned lines is 489 ms, the parse alone 338 ms |
| fold | system | no boundary is crossed in the library; **Open** for the browser's rendering |
| fold | file or class | a stack of 64 saved layers was 4.3 times a plain sort and sweep of its spans (fixed, section 5) |
| fold | function | reading markers is 2.2 ms of a 480 ms region view: nothing found |
| fold | code | the lexer is 41% of planning a fold view, tree walking about 10%; none of this project's functions shows above 2% |
| edit | helicopter | the whole canvas was copied for each reply (fixed, section 1) |
| edit | system | a working-tree request asked git about the whole tree (fixed, section 2) |
| edit | file or class | `apply` finds every line of the file before the edit, 14 times a copy of it (pass 2) |
| edit | function | the stream guard split the whole reply again at every chunk (fixed, section 6) |
| edit | code | a 20 s soak of one row: splitting the file into lines is the largest of the program's own samples, 1.5 us of an applied edit's 6 (the line cursor, pass 2) |
| follow a run | helicopter | each poll replayed the review log (fixed, section 2) |
| follow a run | system | polled once a second; pushing waits for Fabric W4 |
| follow a run | file or class | a store poll is 1 us and a session refresh 114 us: nothing found |
| follow a run | function | checking 1e3 targets against 1e5 claims is 410 us: nothing found |
| follow a run | code | a 25 s soak of a session refresh: the line diff 18% and building the delta 11% of the program's samples, no one loop; 114 us in a journey polled once a second: nothing viable |
| replay a cut | helicopter | 200 commits over 2e4 lines take 1.1 s, a parse of each changed file at each commit; `at()` from a checkpoint is 128 ms |
| replay a cut | system | texts come in one `cat-file` batch (asserted by the history test): nothing found |
| replay a cut | file or class | copying an index is 0.14 ms at 1e4 lines and a checkpoint is taken every 50 commits, under 1% of a replay: nothing found |
| replay a cut | function | replaying an event is 1 us (store, session) and a claim 2.9 us: no reference row yet |
| replay a cut | code | the lexer is 37% of replaying 200 commits; comparing block bodies (`tokensOfBlock`) 3%, the largest of this project's own |

Parsing is the largest cost in three of the five journeys (browse, fold, replay). Pass 2's system question is therefore whether to parse less: keep trees
for unchanged text, or re-parse incrementally from the edit.

