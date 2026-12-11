# Scale: very large repositories and the work around them

Status: partly built; sections 6.0 to 6.8 hold the measurements (latest passes 2026-12-09). This is the one home for scale: the target profiles, the requirements they set,
the design that answers them, and the budgets. It consolidates what was in USE_CASES.md (U4), BACKBONE.md section 12 and the scale rows of
REQUIREMENTS.md, which now point here.

## 1. The rule

**Cost is proportional to what is touched, never to the repository** (R-SCALE-1). What is touched is the paths a view shows, an anchor names, a
subscription's area covers, a commit changes, or a change's diff modifies. Every structure below exists to keep that rule at the sizes of
section 2.

## 2. Two target profiles

Scale has more than one shape. A repository can be large in lines, or large in files, history and concurrent work. The design is checked against
both shapes.

| measure | **A. the largest published monorepo** (lines-dominated) | **B. a private product monorepo** (work-dominated; measured locally 2026-11-18) |
|---|---|---|
| tracked files | about 9 million | 440,000 |
| what the files are | source, mostly | a third are metadata sidecars beside assets (147,000); 62,000 images; 72,000 C#, 33,000 C/C++ headers, 9,000 C++ sources; 26,000 text, 11,000 Markdown; about 25,000 serialised scene and asset files |
| lines of source | about 2 billion | about 30 million lines of code, plus about 10 million of text and Markdown |
| commits | about 35 million | about 920,000 in trunk's ancestry, over nineteen years |
| git directory | (server-side) | 430 GB on the developer's disk; 107 million objects in 190 packs (170 GiB) |
| branches | | 12,400 remote branches; release branches with ports between them |
| change volume | | about 1,700 pull requests opened and 1,500 merged per week (about 300 merges per working day); 2,550 open at once, 55% of them drafts |
| how developers hold it | a virtual file system | several full clones per developer, and up to tens of worktrees per clone (18 on the measured one), one per line of work |

Profile A is the published size of the largest known monorepo (Google, 2015). Profile B was measured on a working checkout of a private
repository and is recorded here **without its name** (AGENTS.md: a public repository never names a private one). Public stand-ins for S3 are large
open repositories (the Linux kernel, Chromium) cloned locally, each download approved by the owner.

**What each profile stresses.** Profile A stresses the index: lines to scan, blocks to hold, a history too long to replay. Profile B stresses
everything else. Most files are not code. The git directory alone is larger than most disks' free space. History is wide (thousands of branches)
as well as long. Hundreds of changes merge each day while thousands are open, and every developer keeps several clones. A design that meets A
alone would still fail B, by indexing sidecar files as code, by keeping one cache per clone, or by recomputing every open change's footprint on
each trunk merge.

## 3. Requirements

From profile A (stated in U4 since 2026-11-17):

| requirement | why | today's code |
|---|---|---|
| **Lazy, per-path indexing.** A path is indexed when first needed, never the whole tree. | 10^7 files cannot be read for one view | `BlockIndex` indexes what it is fed: fine, the consumer decides (unchanged) |
| **Content-addressed reuse.** Blocks of a file are computed once per blob (its git object id) and shared across revisions, branches and clones. | most files are identical across most revisions | built (S1): a file is keyed by its content id (`BlockIndex::textId`), and an unchanged text costs one hash. Not yet shared across clones (A19, with the per-user cache) |
| **No full texts held.** The index keeps hashes, spans and sketches, and fetches text from the document source on demand. | 10^9 lines of text do not fit in memory | built (S1): no text and no token set is held when a `TextSource` is set; the rules read text back through it (section 6.3) |
| **Sub-linear candidate search.** Revive, merge and hunk matching use a sketch index (MinHash with locality-sensitive hashing), not a scan. | a scan over every retired block is quadratic across history | built for revive (S1): a (signature, name) table and an exact prefix-filter posting index; the merge rule still scans live blocks, through a 128-bit filter per block (S2 removes it) |
| **Per-path history.** Replay follows one path's revisions with rename detection and checkpoints, never every commit of the tree. | replaying 10^7 commits for one anchor is impossible | built (G1): `RevisionIndex` replays per scope along first parents, with checkpoints (section 6.2) |
| **Sharded store and log.** Items, events and indexes are partitioned by path prefix; queries read only the shards of their area. | one log of a monorepo's events is too large to replay | the store core is built (B1, one log); sharding by path prefix is not (S4) |
| **Bounded output.** Snapshots and views are scoped by a query, never "everything". | `layeredJson` writes every file and block | fine for U1; scoped writers for U3, U4, U12 |
| **Linear, correct parsing.** O(n) per file in every language. | the brace and indent heuristic is fast but language-blind | `foldRegions`; providers and tree-sitter ([block discovery](clean/block-discovery/README.md)) |

Added from profile B (2026-11-18):

| requirement | why | design |
|---|---|---|
| **Kinds before blocks.** Every path is classified cheaply (by path and name, then the first bytes) before any parse: code, document, data, sidecar, binary. Binary files get no blocks; sidecars and serialised assets are data formats, indexed only when a document policy asks. | two thirds of profile B's files are not code; parsing them as code makes wrong blocks and wastes the budget | the provider registry's detection (block discovery spec, section 3) runs first and is total; `kinds@1` is a document policy |
| **One cache per user, shared across clones.** Per-blob tables (blocks, sketches) are keyed by object id and shared by every clone and worktree of the same repository on the machine; per-clone state is small. | several 430 GB clones per developer: per-clone caches multiply cost by the number of clones | amendment A19 |
| **History may be incomplete.** Partial clones (missing blobs), shallow clones (missing history) and objects fetched on demand are normal. An anchor or replay that needs a missing object reports it as unknown and asks the source; it never fails the view. | profile B's history is too large to require in full; developers trim it | amendment A20 |
| **Wide history.** Replays go along one branch's first parents, per path; release branches are replayed separately from their branch points; ports are links (CHANGE_VIEWS.md), not merges. | 12,400 branches; release lines live for years | `RevisionIndex` per (branch, path) |
| **Incremental under merge load.** A trunk merge updates what it touched: its changed paths' blocks, the open changes whose footprints meet them (drift), the subscriptions whose areas cover them. Cost is proportional to the merge, not to the open changes. | about 300 merges a working day against 2,550 open changes | the block-to-open-changes index (section 5) |
| **Footprints once per head.** A change's footprint and hunk fingerprints are computed once per (base, head) pair and cached by it; a push recomputes only that change. | 1,700 new changes a week, each pushed many times | content-addressed like blobs |
| **Git as the engine, not the bottleneck.** Per-path history uses git's commit-graph with changed-path Bloom filters; objects are read through one long-lived `git cat-file --batch` per repository; nothing walks the whole tree or all refs per request. | `git log -- path` without Bloom filters reads every commit; a process per object is too slow at 10^8 objects | the git adapter (G1); amendment A21 |

## 4. The design

| part | today | at scale |
|---|---|---|
| classification | by suffix inside `foldRegions` | a total classifier first (section 3), its result cached per path and policy version |
| block discovery | `foldRegions` heuristic per file | a provider per language behind one outline result, measured by a conformance corpus ([block discovery](clean/block-discovery/README.md)); O(n) per file whichever provider |
| block storage | `Block` holds `std::set<std::string>` of tokens and of literals; `BlockIndex::texts_` holds every indexed file's text | a compact block: id, path id (interned), span, signature hash, name (interned), a fixed-size **MinHash sketch** of its tokens (64 x 32 bits); texts fetched from the `DocumentSource` when needed, never held |
| reuse | a path is re-scanned when its text changes | blocks computed **once per blob** and cached by object id in the per-user cache (A19), so a file identical across 10^4 revisions, branches and clones is scanned once |
| reconciliation within a file | signature, then unique name, then Jaccard over token sets | the same order; similarity estimated from sketches; exact comparison only for the few candidates the sketch keeps |
| revive, merge and hunk matching across files | every retired block is scanned | an **LSH index** over sketches (bands of the sketch as bucket keys): candidates in O(1) per block, then the exact rule on those few; retired blocks expire from the index after a horizon (a revival after 10^4 commits is a new block) |
| history | one `BlockIndex` follows one line of texts; `RevisionIndex` (BACKBONE.md section 6) replays a tree | **per-path replay** along one branch's first parents, using git's rename and copy detection to hand cross-file moves to the LSH; checkpoints per path every N revisions; a whole-tree replay is never needed to resolve one anchor |
| store and log | built as one log (B1) | **sharded** by path prefix (a directory subtree per shard, split when large); each shard has its own log segment, snapshot and indexes; a query names its area, and only those shards are read; an item anchored into many areas (a change touching many directories) is stored once and indexed in each shard it anchors into |
| open changes | not built | a **block-to-open-changes index** per shard (section 5) |
| output | `layeredJson` writes every file, block and event | scoped writers: a view or snapshot takes a query and writes only what it covers; the full form remains for U1 |

## 5. Indexes that keep queries proportional

| index | key, value | serves | updated by |
|---|---|---|---|
| per-blob blocks | object id, compact blocks | every view, replay and resolution | a blob seen for the first time |
| sketch LSH | sketch band, block ids | revive, merge, hunk matching (CHANGE_VIEWS.md section 2) | blocks retired, hunks fingerprinted |
| per-path checkpoints | (branch, path, revision), `BlockIndex` state for that path | anchor resolution, history | replay, every N revisions |
| block to open changes | block id, the open changes whose footprints contain it | overlap, conflict, drift, pending overlays | a change pushed (its footprint), merged or closed (removed), a trunk merge (drift) |
| block to items | block id, item keys anchored to it | "what is attached here", subscriptions by area | `item.put` with anchors |
| reverse links | item key, items linking to it | lineage, threads, "what implements this" | `item.link` |

Each index is a **cache**: rebuildable from the document source and the log, never the truth (BACKBONE.md section 4). Each lives in the cache
layer of [DECISIONS.md](DECISIONS.md) section 2, sharded like the store.

## 6. Budgets

First targets; S0 replaces them with measurements, and R-SCALE-2 holds them at 10^5, 10^7 and 10^9 lines.

| operation | budget | gated by |
|---|---|---|
| cold indexing of a code file | at least 1 million lines per second per core | timing: `index cold build 1e5 lines`; every tier: blocks found equal the generator's truth |
| classification of a path | under 10 us, without reading the file for most paths | not yet benchmarked (the classifier is S2's) |
| a compact block | at most 332.6 bytes, with qualified names (owner, 2026-12-07; first aim 200) | every tier: metric `index cold 1e5: live heap bytes per block` (a ceiling, as is the total live heap bytes; section 6.3) |
| a warm anchor resolution | under 10 ms | timing: `index warm resolve and at, x1000` |
| an incremental commit or merge | proportional to the paths it changed and the open changes it meets | timing: `index incremental update, 1e5 lines, per commit`; every tier: events, live blocks and allocations over a fixed 100-commit stream |
| a change's footprint | proportional to its diff; computed once per (base, head) | not yet benchmarked (P0) |
| opening a topic of 25 changes (warm) | under 1 s to the summary | not yet benchmarked (P1) |
| first view of a 440,000-file worktree (cold) | reads only the files the view shows, plus the classifier's cache | not yet benchmarked (S2) |
| resident memory | proportional to the paths touched, not the repository | every tier: metric `index cold 1e5: live heap bytes` (a ceiling) |
| disk per extra clone of the same repository | the per-clone state only: shared per-blob tables are not duplicated | not yet benchmarked (B1) |
| the interchange file of a turn (`layeredJson`) | proportional to what changed in the turn, not to the document | every tier: bytes written per turn against cumulative (below); timing: `layeredJson` rows |

Timing is measured locally only (the family rule) and judged against a per-host baseline by the family's sub0perf tooling; the deterministic metrics
(`perf/metrics.json`, the `Sub0Canvas_Bench_metrics` test) run in every tier. How: [TESTING.md](TESTING.md), "Performance".

### 6.0 Measured on the synthetic corpus (2026-11-23, S0 step 3 in part)

`Sub0Canvas_Bench` on the seeded profile A corpus ([bench/corpus.hpp](../bench/corpus.hpp), seed 1), library only, one machine (baseline `windows-x64-intel-core-ultra-9-275hx-24t`: Windows 11,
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

**Re-measured by K0 (2026-11-24, [K0.md](K0.md); mains power, headless Edge 159, p95 of 20 after 2 warm-up).** A generated subtree of the same size (1,590 files, 20,034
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

The design that follows is [AUTHORING.md](AUTHORING.md) section 3.1; the slice is V1a (section 7 there).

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
not isolate projection cost. The format is described in [BACKBONE.md](BACKBONE.md#git-replay-and-frontends).

### 6.3 Built and measured: the compact, lazy block index (S1, 2026-11-24)

What `BlockIndex` is now (`lib/src/block_index.cpp`, `block_index.hpp`), against the numbers of section 6.0 (same corpus, same machine and baseline, mains power; A/B against the pre-change build, two to three interleaved runs each, so read to a few percent):

| what | before | after |
|---|---|---|
| live heap per block, cold 1e5 (no text held) | 2,613 B (2,122 without the held texts) | **319 B** (1.53 MB; 4,800 blocks): above the first 200 B aim |
| allocations, cold 1e5 | 917,863 (85 per block) | 14,298 (3 per block) |
| cold index build, 1e5 lines | 45-50 ms | 18 ms (2.6 times faster; 5.5 million lines per second) |
| incremental update, per commit | 1.19-1.28 ms | 0.81-0.82 ms |
| warm `resolve` and `at`, x1000 | 3.0 ms (3.0 us each) | 0.10 ms (0.10 us each: 29 times) |
| revive scan, 22 novel blocks against 4,800 retired | 71-74 ms | 2.5-2.8 ms (the copy of the index is 11 ms before, 2.4 ms after); against 486 retired: 8.0 ms to 0.36 ms |
| `history` replay of 200 commits | 450-475 ms | 140-150 ms (3 times); `at()` of a revision from a checkpoint: 52-57 ms to 8.3 ms |
| resolver, 2,000 warm anchors | 9.3-10.4 ms | 3.7-3.9 ms |
| not better | | `layeredJson`: one turn 2.55-2.70 to 2.8-3.0 ms (+10%), eight turns with cumulative events 17.6-20.6 to 21.3-23.7 ms (+10 to +15%); query `events` page of 200 10.2-11.9 to 11.6 ms (+13%); `blocks` of the largest file +3%. Their output grew by the id width (2% to 7%: a birth id is 13 characters, the counter's was 2 to 5), and the events are now written from the compact log without building a `BlockEvent`; a few percent remain, not explained yet |

How the 319 bytes split: a 120-byte record (the `Block`: id string, three interned views, span; and the hash, signature-line and 128-bit token filter), about 27 for the id table, 32 for the block's event in the log, about 110 for its interned name and signature (bytes, index and table). What would reach 200: the event log held in memory is the log module's job (B0; the index can keep a cursor and drop it); the id as a 13-character string and the signature as a string are part of the public `Block`, which Sub0Squad reads.

How the index does this (birth ids, nothing held per live block, the indexed retired set) is in the [block identity design](clean/block-identity/design.md).

Not changed: the rules and their tie orders (by id, and by path then position), checked by `test_doc_layers`, `test_golden_replay`, `test_corpus`'s truth, `test_revision_index` and the mock attempts, whose regenerated files differ from the old ones in the spelling of block ids only (reviewed by canonicalising ids on both sides: 52 files, identical). `test_block_index` covers what S1 added, with the revive and merge thresholds met exactly at the edge.

Remaining against section 4: per-user, per-blob sharing across clones (A19: the analysis cache is per index and off by default); LSH or an inverted index for the merge pass (S2); expiry of retired blocks after a horizon (the retired set and its postings only grow); S0's 10^7 and 10^9 line runs.

### 6.4 Measured: block-level edits on profile B (2026-11-27)

Numbers only. The follow-ups they raised are in [sessions/scale-extraction.md](sessions/scale-extraction.md) section 14. The first gold stages took 3 git calls and
about 4 minutes over a 371-file set; one snapshot per file took over a minute each.

**G2 on library blocks** (362 files of the 30-day hot set, 150 first-parent turns each, 4 snapshot slices): 1,093 blocks edited at least once; 168 by two or more commits, 40 by three or more, at most 9 on one block; 1,357 edit events, 96.6% of them partial (the hunks cover less than the whole block). Of 10,219 diff hunks, 3,300 (32%) touch no block present at both revisions. The git function-name proxy had counted 1,618 functions hit by two or more commits over the full 30 days; the difference is mostly the window (150 turns) and first-parent turns, which fold a merged branch's commits into one.

**Outside-block hunks are a design signal, not noise.** They are the changes the block model has no place for. A bounded sample (60 files at a fixed stride, 400 commits, one git walk, text-only classification, 2,792 hunks) cannot separate "outside every block" from "inside a large block", because that needs the library's spans. What it does show by text alone: 8% of hunks are comment-only, 4% include or using lines, 1% preprocessor lines, 1% scope or type lines, so about 14% are shapes that sit outside a function by nature; headers carry the most comment and preprocessor hunks (about 20% of header hunks are one of the two); about 75% sit after a named function in git's header, which is where in-block edits and between-block edits look the same. Treat the 32% as an upper bound for that group until the library reports the cause.

A second sample through the library (20 files, 60 turns) did not finish inside its 200 second budget and was stopped, so the cause of each outside hunk is still open. The slice runs of 56 to 93 files and 150 turns take minutes each; whole-bundle growth (files times turns) is the cost, which is what compact turns remove.

### 6.5 Measured: the server's requests and parses (2026-12-08)

Linux, GCC 15, Release, one machine, medians of 41 requests to one `sub0canvas serve` over its pipes.

| what | before | after |
|---|---|---|
| a `peers` request sent just after a 62 ms fold | 62 ms, 16 times the idle server's | 4.9 ms, 1.13 times ([`--workers`](QUERY.md#order-of-answers)) |
| tree-sitter parses for the `file`, `blocks` and `fold` of one file | one an operation or more | 1 |

Every folder and file of this repository through one `serve` (971 files in 167 listings: `tree`, `file`, `blocks`), on the same host: 1.6 s, 23 MiB peak
resident, 9.3 MB received. `file` 0.40 ms at the median, 7.1 ms at the 95th percentile and 30 ms at worst; `tree` 0.40, 0.51 and 0.64 ms; `view.open`
17 ms.

| edit of one line of a 200-line file, against a copy of it (0.41 to 0.46 us) | as found | now |
|---|---:|---:|
| by line numbers | 5.9 us, 14 times | 0.67 us, 1.6 times |
| by SEARCH and REPLACE | 9.4 us, 20 times | 2.15 us, 4.5 times |

Outlining the 954 text files of this repository (parse 815 ms), on the same host: fold targets 242 to 175 ms and the index update 243 to 179 ms (pass 3; not read again after the later marker check).
Replaying 200 commits over 2e4 lines is 1.03 s, of which parsing the changed texts is 0.8 s ([DECISIONS.md](DECISIONS.md) section 9: why they are parsed
whole).

### 6.6 Measured: the backbone's targets against their references (2026-12-08)

Linux, GCC 15.2, Release, the host of `perf/baselines/linux-x64-amd-ryzen-9-8945hx-with-radeon-graphics-32t.json`. The rows are in `Sub0Canvas_Bench`;
the rounds that got each ratio are in the commit messages ([the passes](BACKLOG.md#backbone-performance-acceptance)).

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
(7,172 nodes), inside the budgets of [AUTHORING.md](AUTHORING.md) section 3.2. That was one reading in an embedded Chromium, not K0 at the reference scale.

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

### 6.8 Level against journey after the three passes (2026-12-09)

Each cell is what was found, or "nothing found" with its evidence. Figures are in sections 6.4 to 6.7; what is left is in
[BACKLOG.md](BACKLOG.md#backbone-performance-acceptance).

**Browse and fold**

| level | browse | fold |
|---|---|---|
| helicopter: the right work? | the viewer asks for a folder or a file as it is opened; the whole repository through one `serve` is 1.6 s | folding every source file: median 1.1 ms, 95th 8.2 ms; one parse an opened file |
| system: boundaries | git processes replaced by a reader left running; a slow request no longer holds others (`--workers`, 16 to 1.13 times) | `file`, `blocks` and `fold` parsed one text each: now one parse |
| file or class | a first open is 1.29 times one parse | one projection for both outlines would save 8%: left |
| function | C and C++ trees walked up to three times: walked less, outputs unchanged | `foldRegions` 1.23 to 1.14 times the parse on generated C++ (real files outline at 1.3 to 1.8 times theirs) |
| code | nothing found in our code: the grammar's lexer is 31% of a served file | the lexer is 41% of planning a view; a marker test pushed the line reader out of line (19% slower), fixed |

**Edit, follow a run, replay**

| level | edit | follow a run | replay a cut |
|---|---|---|---|
| helicopter | each edit replayed the whole log: 122 ms after 720 edits, now 11 ms and flat | `presence` and `peers` 1.2 ms median, 1.6 ms 95th (no reference row) | 200 commits over `lib` and `app`: 6.3 s pinned to one core, from 7.0 (7.3 s unpinned, as in 6.7) |
| system | 26 git processes a request, now 7 for the edit itself and 1 for `prepare` | claims held and only what is new read; one `for-each-ref` a request | a changed file is parsed whole, 78% of a replay ([DECISIONS.md](DECISIONS.md) section 9) |
| file or class | the log, working tree and each edited file's canvas are held (3 MiB more at peak) | a reply copied the whole canvas history: only the edited files now | parsers pooled; a cache of tokens by line was tried and dropped (flat, 44% more allocations) |
| function | by lines 14 to 1.6 times a copy; by SEARCH 20 to 4.5 times | the stream guard was quadratic: 1.18 times the least code that does it | revived blocks matched through sorted indexes (63 to 87% faster) |
| code | 87% of the server's CPU re-hashed old revisions, gone; newlines counted many at once | line fingerprints compared many at once | a byte table and a stack set for tokens (7.0 to 6.3 s); tree-sitter is over half of this replay's CPU |

Not covered by any pass: the viewer's own timing (K0 has no browser to drive on this host), and so the JSON, native and Wasm forms on its path.
Reference bars outside `Sub0Canvas_Bench`: the server walk's and the journeys' tails, from scripts that were not kept.

## 7. Proving at scale

| rung | data | what it proves |
|---|---|---|
| S0 | a deterministic synthetic corpus, streamed: profile A's line counts **and** profile B's mix (non-code files, sidecars, binaries, wide branches, change sets with known lineage) | budgets and identity truth at 10^5, 10^7, 10^9 lines |
| S3 | large public repositories cloned locally | the budgets and G1's identity checks on real code |
| S3-private | profile B's repository, on the owner's machine | the budgets on a work-dominated monorepo, the per-user shared cache, partial clones, merge load. **Only numbers are published** (CHANGE_VIEWS.md section 7) |

## 8. Risks

* **Sketch similarity near the thresholds** can miss or invent a match. S2 measures recall and precision against the exhaustive rule on S0's
  corpus, and the exact rule always confirms a candidate.
* **Heuristic folding on unusual code** gives wrong blocks at every commit. tree-sitter for the languages that matter, chosen by measurement on
  S3's repositories.
* **Caches shared across clones** must never mix repositories. Keys include the repository's identity (its root commit), and a cache entry is
  keyed by object id, so a wrong entry cannot be served for different content.
* **Interned and cached state** must survive restarts: it is a cache, rebuilt from the document source, never the truth.
* **A private profile can leak through its numbers** if they are specific enough to identify the source. Publish rounded counts and ratios, never
  paths, names or anything a search would match.
