# Scale: very large repositories and the work around them

Status: partly built; section 6 holds the budgets, the current block-index costs (6.3) and the latest pass (6.8), and earlier measurements are in [sessions/scale-measurements.md](sessions/scale-measurements.md). This is the one home for scale: the target profiles, the requirements they set,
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

Moved to [sessions/scale-measurements.md](sessions/scale-measurements.md) (2026-12-11, P2-A5): dated measurement record; the budgets above and sections 6.3 and 6.8 are the current figures.

### 6.1 Measured: whole-bundle snapshots of profile B (2026-11-18)

Moved to [sessions/scale-measurements.md](sessions/scale-measurements.md) (2026-12-11, P2-A5): dated measurement record; the budgets above and sections 6.3 and 6.8 are the current figures.

### 6.2 Measured: the revision index (G1, 2026-11-24)

Moved to [sessions/scale-measurements.md](sessions/scale-measurements.md) (2026-12-11, P2-A5): dated measurement record; the budgets above and sections 6.3 and 6.8 are the current figures.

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

Moved to [sessions/scale-measurements.md](sessions/scale-measurements.md) (2026-12-11, P2-A5): dated measurement record; the budgets above and sections 6.3 and 6.8 are the current figures.

### 6.5 Measured: the server's requests and parses (2026-12-08)

Moved to [sessions/scale-measurements.md](sessions/scale-measurements.md) (2026-12-11, P2-A5): dated measurement record; the budgets above and sections 6.3 and 6.8 are the current figures.

### 6.6 Measured: the backbone's targets against their references (2026-12-08)

Moved to [sessions/scale-measurements.md](sessions/scale-measurements.md) (2026-12-11, P2-A5): dated measurement record; the budgets above and sections 6.3 and 6.8 are the current figures.

### 6.7 Measured: an edit through the server (2026-12-09)

Moved to [sessions/scale-measurements.md](sessions/scale-measurements.md) (2026-12-11, P2-A5): dated measurement record; the budgets above and sections 6.3 and 6.8 are the current figures.

### 6.8 Level against journey after the three passes (2026-12-09)

Each cell is what was found, or "nothing found" with its evidence. Figures are in [sessions/scale-measurements.md](sessions/scale-measurements.md) (sections 6.4 to 6.7); what is left is in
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
