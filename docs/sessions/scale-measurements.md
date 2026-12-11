# Scale measurements: the earlier passes

Record moved out of [SCALE.md](../SCALE.md) section 6 on 2026-12-11 (P2-A5). Dated measurements, kept for provenance: each section keeps its date, corpus and machine. The budgets, the current block-index costs (6.3) and the latest pass (6.8) stay in SCALE.md; nothing here is a current figure unless SCALE.md still cites it.

### 6.0 Measured on the synthetic corpus (2026-11-23, S0 step 3 in part)

`Sub0Canvas_Bench` on the seeded profile A corpus ([bench/corpus.hpp](../../bench/corpus.hpp), seed 1), library only, one machine (baseline `windows-x64-intel-core-ultra-9-275hx-24t`: Windows 11,
MinGW-w64 GCC 16.2, Release, mains power, load 5-6%, 5 interleaved rounds, noise 0.2% to 4%). Not yet measured: 10^7 and 10^9 lines (the stream exists; the benchmark does not use it),
profile B, a real repository. Medians:

| what | size | result | against the budget |
|---|---|---|---|
| cold index build | 100,145 lines, 262 files, 4,800 blocks | 59 ms: 1.7 million lines per second | meets the 1 M lines per second guess |
| incremental update | a commit of a stream (1-4 edits, 2.6 files) | 1.46 ms per commit (0.56 ms per file touched) | about 2.5 times the cold cost per file: reconciliation and revival, not just parsing |
| warm resolve and `at` | 1,000 ids of the 1e5 index | 3.5 us each | far under 10 ms |
| `foldRegions` | 190 C++ files, 3,597 regions; 72 Python files, 1,203 regions | 6.7 ms and 1.5 ms: 11.7 and 5.1 times a hand-written scan of the same text | the brace heuristic is not the dominant cost of the cold build |
| revive scan | a file of 22 novel blocks against 486 and 4,800 retired blocks | 7.7 ms and 73.6 ms (the copy of the index is subtracted): linear, 0.7 us per (new block, retired block) | extrapolated, at 10^6 retired blocks one novel block costs about 0.7 s: the scan must go before history is indexed (S1) |
| `applyReply` | 1, 10, 50 single-line operations over five files (the canvas copy included) | 0.18, 0.50 and 0.65 ms | not a scale concern |
| `layeredJson` | 58 files, 988 blocks, 2e4 lines | 2.8 ms for one turn; eight turns 17.8 ms per-turn against 22.7 ms cumulative | |
| heap | the cold 1e5 index | 12.5 MB live: 2,613 bytes per block, 2,122 without the held texts; 85 allocations per block | **13 times the 200-byte target**: S1's compact layout is needed (the xfail) |

Bytes written for eight turns of the 2e4-line corpus (22 files changed over the turns): cumulative events with inline texts, which Sub0Squad writes today, 6.23 MB; per-turn
events with inline texts 5.49 MB; cumulative events with texts by content id 2.87 MB; per-turn events with texts by id 2.13 MB, **34% of today's**. Texts by id carry most of
the saving; per-turn events matter more as the event log grows. All are exact metrics, so a change to the format shows as a number that moved.

### 6.1 Measured: whole-bundle snapshots of profile B (2026-11-18)

The first measurement on real code: `sub0canvas snapshot` (app/) over subtrees of profile B's repository, on the owner's machine (Windows 11,
MinGW GCC 13, Release, mains power, one run each, so read the timings to about 20%). Scopes are named by size only. "Turns" is the number of
commits replayed; every turn is written in full (`layeredJson` repeats every file's text and the cumulative event log).

| scope (code files) | turns | snapshot time | snapshot peak memory | bundle | blocks | viewer model: parse + load (Node) | viewer heap |
|---|---|---|---|---|---|---|---|
| 5 | 1 / 8 | 1.1 s / 5.1 s | 6 / 8 MB | 0.1 / 0.7 MB | 80 | 3 / 8 ms | 5 / 7 MB |
| 230 | 1 / 8 | 1.3 s / 5.8 s | 37 / 97 MB | 5.5 / 43 MB | 3,526 | 41 / 351 ms | 35 / 235 MB |
| 1,590 | 1 / 8 | 2.0 s / 6.4 s | 136 / 524 MB | 27 / 213 MB | 20,280 | 195 ms / 1.6 s | 161 MB / 1.1 GB |
| 4,369 | 1 / 8 | 3.3 s / 12 s | 346 MB / 1.3 GB | 66 / 517 MB | | | |
| 19,162 | 1 | 10 s | 1.3 GB | 244 MB | | | |

The first run took 229 s for the 19,162-file scope: the commits layer looked each event's block up with `BlockIndex::resolve`, which scans every
live block, so the base turn was quadratic in blocks. The tool now builds one id map per turn (the numbers above are after the fix); `resolve`
itself stays linear until S1's compact index keys blocks by id.

In the browser, served from git by `tools/serve.mjs` (1 turn):

| scope | fetch (snapshot made on request) | first render | every later click (a full re-render) | DOM nodes | of which the block list |
|---|---|---|---|---|---|
| 230 files | 1.8 s | 0.37 s | 0.28-0.34 s | 11,444 | |
| 1,590 files | 4.0 s | 2.4 s | **1.9-2.1 s** | 65,397 | 60,238 (20,075 rows) |

**Re-measured by K0 (2026-11-24, [K0.md](../K0.md); mains power, headless Edge 159, p95 of 20 after 2 warm-up).** A generated subtree of the same size (1,590 files, 20,034
blocks, 3 turns, 60,896 DOM nodes; shorter files than real code, so not the same page, and a different machine state) costs **0.38-0.46 s p50 per click** (p95 0.41-0.58 s), about
a fifth of the 1.9-2.1 s above, and a first view of 0.70 s (bundle fetched; no snapshot). Every click is still the same full re-render, so the shape of the finding holds and the
budgets of AUTHORING.md section 3.2 are breached by 2.3x to 11.6x on this scope (a filter keystroke matching every block: 223 ms against 30). The mirror (49 files) is inside every
budget, at the idle frame. Slow interactions are recorded, not fixed here: V1a fixes them (K0.md, "What V1a must fix").

**What the numbers say.**

1. **Making a snapshot is not the bottleneck.** Seconds even for 19,000 files, and git's own work (history for a pathspec, one `cat-file` batch
   per turn) is a small part of it. Its memory (1.3 GB) is the whole bundle assembled in one string beside the library's `BlockIndex`, which holds
   every text and token set: deltas (point 2) and S1's compact index (section 4) remove both.
2. **Whole bundles grow as files times turns.** Every turn repeats every file and the whole event log, so 8 turns of 1,590 files is 213 MB to
   move, parse and hold, of which a few megabytes are new. A turn should carry only what changed: per-turn events (`eventsFrom`, BACKBONE.md
   section 3.3, already proposed for B0) and files by content id, each text sent once.
3. **The page, not the data, breaks first.** At 20,000 blocks every click costs about 2 s, because each render rebuilds every pane, and 92% of
   the page is a block list nobody reads in full. Cost must follow what is on screen (R-AUTH-1), and a change must touch only what it changes.
4. **Live use needs patches, not reloads.** Today the only way to see new data is to reload the bundle, which resets the reader's place. With
   several people and agents writing, updates arrive continuously; each must reach the open page as a small event that updates only the parts
   it concerns, leaving the reader's scroll, selection, folds and unsent input alone (R-AUTH-12). This is a requirement of the multi-user and
   agentic use cases, not an optimisation.

The design that follows is [AUTHORING.md](../AUTHORING.md) section 3.1; the slice is V1a (section 7 there).

### 6.2 Measured: the revision index (G1, 2026-11-24)

`RevisionIndex` (per-scope first-parent replay, checkpoints every 50 revisions) on the synthetic stream of S0's corpus: 200 commits over 2e4 lines (58 files, 507 changed paths), no git, one machine (baseline `windows-x64-intel-core-ultra-9-275hx-24t`, Windows 11,
MinGW-w64 GCC 16.2, Release, interleaved rounds, noise 0.4% to 1.3%; the rows were new at the time of this measurement). Deterministic facts gate in every tier (`perf/metrics.json`, `history ...` keys).

| what | result | against the budget |
|---|---|---|
| a 200-commit replay including the baseline (a cold build of the 58 files) | 551 ms: 2.75 ms per commit | the brief's 30 s: met by 50 times |
| the same, cost per commit | **one `BlockIndex::update` per path changed**: 507 updates for 507 changed paths (493 texts read, the rest deletions) | R-SCALE-1: exact metric |
| a scope of five files over the same 200 commits | 66 commits replayed (those that touched it), 70 updates and 70 texts read, 12 ms: 0.18 ms per commit | R-SCALE-9: no revision outside the scope is replayed or read |
| a question about revision 125, with a checkpoint at 100 | 26 commits replayed (not 126), 69 ms, most of it copying the checkpoint's index | checkpoints bound a replay |

On real local repositories through git (`sub0canvas history`, Windows, one run each, so read to about 20%; the repositories are described by shape only): a small project (71 first-parent commits, a directory scope that 11 of
them touched) took 0.73 s over 9 git processes; a larger C++ project (291 first-parent commits, its source directory as the scope, 142 revisions changed it, 775 updates, 745 texts read in 3 batches) took 4.9 s over 47 git
processes, of which 40 were whole-diff queries asked because a file was added in the scope (the rename chase). About 30 revisions a second end to end: on Windows the process count, not the replay, is the cost
(about 0.1 s per git process), and the next gain is fewer processes (a stopping revision, batching the added-file diffs; the long-lived `cat-file --batch` is built), not a faster index. Not measured: memory (the index holds every
text and a copy per checkpoint until S1), a partial clone's cost, a repository of 10^5 commits (S3).

On Sub0Canvas commit `1cd2be4` (Linux, GCC 15, Release), the `history` command with `--max 20 -- lib/src app` returned 616 live blocks.
After one warm-up, ten interleaved invocations per mode measured a 54.0 ms end-to-end median for both `--blocks` (52.8–54.6 ms) and
`--blocks-binary` (53.0–54.3 ms). JSON wrote 60,236 bytes and the binary table wrote 77,232 bytes. The binary includes signatures that
the JSON view omits. The timings include process launch, Git reads, replay and output. This experiment establishes no speedup and does
not isolate projection cost. The format is described in [BACKBONE.md](../BACKBONE.md#git-replay-and-frontends).

### 6.4 Measured: block-level edits on profile B (2026-11-27)

Numbers only. The follow-ups they raised are in [sessions/scale-extraction.md](../sessions/scale-extraction.md) section 14. The first gold stages took 3 git calls and
about 4 minutes over a 371-file set; one snapshot per file took over a minute each.

**G2 on library blocks** (362 files of the 30-day hot set, 150 first-parent turns each, 4 snapshot slices): 1,093 blocks edited at least once; 168 by two or more commits, 40 by three or more, at most 9 on one block; 1,357 edit events, 96.6% of them partial (the hunks cover less than the whole block). Of 10,219 diff hunks, 3,300 (32%) touch no block present at both revisions. The git function-name proxy had counted 1,618 functions hit by two or more commits over the full 30 days; the difference is mostly the window (150 turns) and first-parent turns, which fold a merged branch's commits into one.

**Outside-block hunks are a design signal, not noise.** They are the changes the block model has no place for. A bounded sample (60 files at a fixed stride, 400 commits, one git walk, text-only classification, 2,792 hunks) cannot separate "outside every block" from "inside a large block", because that needs the library's spans. What it does show by text alone: 8% of hunks are comment-only, 4% include or using lines, 1% preprocessor lines, 1% scope or type lines, so about 14% are shapes that sit outside a function by nature; headers carry the most comment and preprocessor hunks (about 20% of header hunks are one of the two); about 75% sit after a named function in git's header, which is where in-block edits and between-block edits look the same. Treat the 32% as an upper bound for that group until the library reports the cause.

A second sample through the library (20 files, 60 turns) did not finish inside its 200 second budget and was stopped, so the cause of each outside hunk is still open. The slice runs of 56 to 93 files and 150 turns take minutes each; whole-bundle growth (files times turns) is the cost, which is what compact turns remove.

### 6.5 Measured: the server's requests and parses (2026-12-08)

Linux, GCC 15, Release, one machine, medians of 41 requests to one `sub0canvas serve` over its pipes.

| what | before | after |
|---|---|---|
| a `peers` request sent just after a 62 ms fold | 62 ms, 16 times the idle server's | 4.9 ms, 1.13 times ([`--workers`](../QUERY.md#order-of-answers)) |
| tree-sitter parses for the `file`, `blocks` and `fold` of one file | one an operation or more | 1 |

Every folder and file of this repository through one `serve` (971 files in 167 listings: `tree`, `file`, `blocks`), on the same host: 1.6 s, 23 MiB peak
resident, 9.3 MB received. `file` 0.40 ms at the median, 7.1 ms at the 95th percentile and 30 ms at worst; `tree` 0.40, 0.51 and 0.64 ms; `view.open`
17 ms.

| edit of one line of a 200-line file, against a copy of it (0.41 to 0.46 us) | as found | now |
|---|---:|---:|
| by line numbers | 5.9 us, 14 times | 0.67 us, 1.6 times |
| by SEARCH and REPLACE | 9.4 us, 20 times | 2.15 us, 4.5 times |

Outlining the 954 text files of this repository (parse 815 ms), on the same host: fold targets 242 to 175 ms and the index update 243 to 179 ms (pass 3; not read again after the later marker check).
Replaying 200 commits over 2e4 lines is 1.03 s, of which parsing the changed texts is 0.8 s ([DECISIONS.md](../DECISIONS.md) section 9: why they are parsed
whole).

### 6.6 Measured: the backbone's targets against their references (2026-12-08)

Linux, GCC 15.2, Release, the host of `perf/baselines/linux-x64-amd-ryzen-9-8945hx-with-radeon-graphics-32t.json`. The rows are in `Sub0Canvas_Bench`;
the rounds that got each ratio are in the commit messages ([the passes](../BACKLOG.md#backbone-performance-acceptance)).

| target | reference | ratio at the start | now | what the rest is |
|---|---|---:|---:|---|
| apply a reply, 1000 revisions of history (0.67 us) | a copy of the edited file (0.42 us) | 6,700 | 1.6 | |
| a file request on a working tree (12.8 ms, a FUSE volume) | `git status` of the one path (10.5 ms) | 7.0 | 1.2 | the git process |
| read 100 files at a revision, by id (1.77 ms) | the same ids from a `git cat-file --batch` left running (1.45 ms), the timing run of 2026-12-09 | 1.27 | 1.23 | below the bar. Read by path it was 3.5 times libgit2 by id, which compared two different questions |
| a blob read (24 us) | one from a `git cat-file --batch` left running (20 us) | 55 | 1.2 | |
| a first open of a served file of 3000 lines (17.7 ms) | one tree-sitter parse (13.7 ms) | 2.84 | 1.29 | the git process, and a second walk of the tree |
| stack 64 saved layers of 8192 spans (1.46 ms) | sort the spans' ends and sweep once (1.82 ms) | 4.3 | 0.8 | |
| judge a streamed reply of 1000 lines in 64 B pieces (93 us) | the least code that counts cycles (79 us) | 2.7 | 1.18 | against the floor first used, counting newlines, it was 55 times |
| `foldRegions` of 1e5 lines (383 ms C++) | the parse alone (335 ms) | 1.23 | 1.14 | parsing |
| a poll that finds one new event (658 B) | the event itself (382 B) | 1.7 | 1.7 | the envelope and the frontier |

Reference bandwidths of the host: copying 64 MiB 4.4 ms (15 GB/s), searching it for a byte 1.3 ms (53 GB/s), a 1 KiB message each way over loopback 11 us.

Parsing is the largest cost of browsing, folding and replaying: the grammar's lexer is 31% of a served file, 41% of planning a fold view and 37% of a
replay. In a browser, folding a 1,476-line file takes 18 ms the first time (8.6 ms of it the request) and lays out in 8 ms folded and 35 ms in full
(7,172 nodes), inside the budgets of [AUTHORING.md](../AUTHORING.md) section 3.2. That was one reading in an embedded Chromium, not K0 at the reference scale.

Not reported by pass 1: tail latency, and live memory or peak resident size for the targets above (the index's heap is gated by the metrics). Not judged by
the timing baseline: the viewer (K0 has no browser to drive on this host).

**What moved since the first baseline** (the timing run of 2026-12-09 against the one recorded before the passes, medians of 5 rounds):

| rows | moved | from |
|---|---|---|
| `applyReply` 1, 10 and 50 ops | 97 to 98% faster | the log and canvas work of passes 1 and 2 |
| revive scan, 1e3, 1e4 and 1e5 lines | 88, 84 and 63% faster | matching blocks through sorted indexes (`b2d57b4`), before the passes |
| saved view stack, 64 layers | 72% faster | pass 1 |
| C++ outliner, Tree-sitter: warm view; cold and index | 29%; 9% faster | the projection walk |
| index update and history replay | 11 to 12% faster | the walk, pooled parsers and the token rounds, not separated |
| session refresh of a tip view | 9% slower, inside its tolerance | not traced |

Rows added during the passes have no earlier value; the other rows of the first baseline moved less than 9%.

### 6.7 Measured: an edit through the server (2026-12-09)

One `edit` of a file through `serve`, on the same host; the review log starts empty and grows by one edit each time.

| edits already in the log | before | now |
|---|---:|---:|
| 0 to 60 | 34 to 40 ms | 10.8 ms |
| 240 | 62 ms | 10.8 ms |
| 720 | 122 ms | 10.9 ms |

Tails and the server's peak resident size by journey, through one `serve` over this repository:

| journey | requests | median | 95th | worst | peak |
|---|---:|---:|---:|---:|---:|
| fold every source file | 464 | 1.1 ms | 8.2 ms | 18 ms | 23 MiB |
| edit, `prepare` and write | 50 | 12.4 ms | 14 ms | 36 ms (the first, which reads the log) | 16 MiB (13 before the log was held) |
| follow, `presence` and `peers` | 600 | 1.2 ms | 1.6 ms | 14 ms | 17 MiB |
| replay, 200 commits | 11 | 7.3 s | 7.4 s | 7.4 s | 34 MiB |

What remains of an edit is git, seven processes: `status` of the one path, a `for-each-ref` of the log's refs under the lock and another before the
commit, `hash-object` of a body, `fast-import` (which starts `unpack-objects`) and `update-ref`; `prepare` adds one `for-each-ref`.

Three harnesses time an edit, and each reads differently: the first table is `edit` alone through `serve` over this repository; the tails table adds
`prepare`; and `Sub0Canvas_Bench` judges `prepare` and `edit` on its own small repository as `git edit a file`, 10.8 ms in the timing run of 2026-12-09
against 3.3 ms for one `git fast-import` of three blobs and a write of the file (3.3 times). The reference leaves out the reads and the ref's compare-and-swap. An edit writes
6 loose objects, about 24 KiB of disk blocks for a file of 6.4 KB, which git's collector packs.

