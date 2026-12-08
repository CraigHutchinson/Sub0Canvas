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
the edit would also serve the stream guard, which counts the file's newlines again for every SEARCH line. For pass 2.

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

## References of this host

Rows `roofline ...` and `git kept-open reader ...`: copying 64 MiB 4.4 ms (15 GB/s), searching it for a byte 1.3 ms (53 GB/s), a 1 KiB message each way over
loopback 11 us, one blob from a `git cat-file --batch` left running 13 us.

## Next target: git is started for every question

Level: system. Journey: browsing a repository (each folder and each file is a git process). One blob costs 1.27 ms against 13 us from a reader left running,
a ratio of about 100. A `GitSource` that keeps one reader would answer blobs and trees through it; it needs a child held open in both directions, which
neither this repository's runner nor Sub0Platform's offers yet.

