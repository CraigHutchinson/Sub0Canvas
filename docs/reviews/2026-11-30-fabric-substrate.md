# Consolidated review and plan: reuse, and the Sub0 substrate (2026-11-30)

**Question.** Which of Canvas's larger areas are reusable mechanisms, and how should the Sub0 packages come together, around Sub0Fabric, into one substrate?

**Snapshot** (`origin/main`, fetched 2026-11-30): Canvas `ab67a0a`, Fabric `ba73617`, Platform `0e675b4`, Perf `2edad64`, Squad `7930670`, LlmEngine `2040440`,
Log `89540d2`, Pub `e7e8fc3`, Pipeline `3d11ffe`, MemPage `ae42569`, TieredCache `e231e45`, the family `.github`. All public.

**How far this goes.** Reading only: one reviewer, nothing built or run (a timing run had the machine). Canvas: interfaces and includes of the store, inboxes,
query, claims and the document source, and `file_log.cpp` in full. The insides of the block index, resolver, sessions and views were **not** reviewed. Other
repositories: build files, public headers and design documents. A statement about what a program would do when run is marked *from reading*.

## 1. Verdict

The substrate has the right bottom two layers (Platform for the operating system, Fabric for the durable log) and a sound rule for admitting more: a second
consumer of the same mechanics. It is not yet a substrate: nothing above Platform consumes Fabric, Fabric has no tag, and the family has no document that says
what the substrate is. Meanwhile Canvas is about to build, for its agent-review work, a second copy of most of what Fabric already ships, under different
contracts. That is the cheapest moment to settle them, and it passes when those packages start. Below the log the same pattern repeats in the build: five
versions of "a module list that the build enforces", the newest of them Canvas's own, added today.

## 2. What the substrate is (proposed)

| layer | package | gives | may depend on |
|---|---|---|---|
| S0 operating system | Sub0Platform | files, append, locks, leases, processes, sockets, per-user directories | nothing of the family |
| S1 records (pure) | Sub0Fabric `pure` | record and shapes, segment bytes, order policies, merge, per-writer cursor | simdjson |
| S2 durability and delivery | Sub0Fabric `io`; later `protocol` and `transport` (its W3, W4) | the store, then the query and event protocol, then stdio and HTTP+SSE | S0, S1 |
| consumers | Canvas `app/`, Squad, LlmEngine | domain | S0 to S2; **domain cores link no I/O layer** (Canvas's core never links Fabric `io`) |
| tooling plane, beside all of them | Sub0Perf; `.github` CI tools; structure checks (C6) | gates | never linked into a product |

**Admission rule** (a package or a module enters the substrate when all hold): a second consumer of the same mechanics exists; it has a contract suite both
sides run; it is MIT; it has a release tag; its budgets are benchmarks; it depends only downwards.

| candidate | verdict now | why |
|---|---|---|
| Platform | **in** (S0) | used by Squad, Fabric, LlmEngine; Canvas uses only its test helper |
| Fabric `pure`, `io` | **in** (S1, S2), once tagged | built for it; no product consumes it yet |
| Perf | tooling plane | Canvas, Squad, Fabric and Math pin the same commit |
| Sub0Log | through a **read-only adapter in Fabric** (as decided) | its segments are per-thread chunks that drop when full; a domain log must never drop. The adapter is a `RecordSource` with a new order policy. Log has no tag to pin |
| Sub0Pub | not now | Fabric's planned live ring is cursor-addressed bytes, not typed delivery; v2 is alpha and says it is not field-tested. Revisit for in-process fan-out in a server |
| Sub0Pipeline | consumers' tools only | a job scheduler is not a log substrate |
| Sub0MemPage, TieredCache | only on measurement | Canvas already set this rule (index outgrowing memory) |
| Math, Physics, ECS, HexGrid, Llm, h264 | outside | different domain. ECS is AGPL or commercial, so it must not enter an MIT substrate |

## 3. Findings

IDs `S`. Lens letters are the review skill's (C same problem solved differently, D duplication across repositories, E contracts before builders, F claims against evidence, G tooling).

### Contracts (fix before the agent-review packages start)

| ID | sev | lens | finding | proposed fix | owner, effort |
|---|---|---|---|---|---|
| S1 | High | C, E | **Two log contracts.** Canvas: `EventSource::since(position)` returns a vector, one log, `Log::append` returns nothing (`lib/include/sub0canvas/event.hpp`). Fabric: `since(Cursor)` streams a merge of writers; `append` and `appendBatch` return `expected`. Agent-review packages 03 and 04 add an atomic batch, a contract suite, a codec and a git-ref store on the Canvas shape, planned to move into Fabric at W6 | write the contract suite against Fabric's contract (append, `since(cursor)`, atomic batch: its backlog 7), with Canvas's `Log` as an adapter over it; then 03 and 04 | both, M |
| S2 | High | C, E | **Two per-writer cursors about to exist.** Canvas inboxes use one lamport number, so a late event is never delivered (known: package 07). Package 07 designs `sub.ack@2` with each writer's highest lamport; Fabric ships `cursor-1`, records consumed per writer, with a stable text form | decide one meaning and one text form before 07. Canvas events carry no `seq`, so first settle whether a position (Fabric) or a lamport value (07) names it | both, S |
| S3 | High | E, F | **Fabric cannot read the file Canvas writes** (*from reading*). `FileLog` writes a `canvas-events-1` header line, then events. Fabric's headerless `lines` framing expects `journal-000001.ndjson`, and `detectShape` matches no shape to a header line. Fabric proves the *record* (a fixture of bare lines captured at v0.3.x), not the *file* | choose: Fabric learns the header, or Canvas moves to Fabric segments with a one-off converter (Canvas's "one account" rule favours the converter) | both, M |
| S4 | Medium | C, D | **`FileLog` is a weaker second store.** Torn-tail cutting, but no writer lock, so two writers can interleave; flush only, no device sync; the whole file read and every line parsed on open. Fabric has the lock, a durability policy, checksums and a sparse index | do not harden `FileLog`; move `app/` to Fabric's store when S1 and S3 are settled | Canvas, M |
| S5 | High | E | **The protocol envelope is about to be copied a second and third time.** `query.cpp` has request parsing, schema name, unknown-member policy, structured errors, page cursors and byte budgets. Package 05 says to copy that shape for `review-1`; Fabric's W3 is "a versioned query and event protocol" with projections | before package 05, factor the envelope into one Canvas module (no behaviour change; the query tests and metrics hold it). That module is what W3 lifts. Its page cursor is an offset into a log that can be reordered (already in TESTING.md), so settle it with S2 | Canvas, then Fabric, M |
| S6 | Medium | C | **No conformance check across repositories.** Fabric's copy of the canvas wire shape and of Squad's journal are static captures; a change in either producer fails nothing. Neither has drifted since the lift (no commits to Squad's journal since 2026-11-23) | shared vectors as Platform does (`conformance/`): the owner of the bytes publishes them, both sides test them | Fabric, S |

### What stops adoption

| ID | sev | lens | finding | proposed fix | owner, effort |
|---|---|---|---|---|---|
| S7 | High | G | **Fabric has no tag** (`Version.cmake` gives 0.0.0), so a consumer must pin a commit, which Canvas's own rule forbids for release builds | tag v0.1.0 after S1 | Fabric, S |
| S8 | High | G | **Two Platform pins.** Canvas pins `v0.2.0`; Fabric, Squad and LlmEngine pin commit `5feccdf` (2026-11-19). CPM takes one version per name, the first declared, so once package 04 links Platform into `sub0canvas_io`, a consumer that declares `5feccdf` first builds Canvas against it silently (*from reading*; today Canvas fetches Platform for tests only). `v0.2.0` is the only tag; the MSVC support merged after it, so Canvas keeps `cmake/platform_msvc.cmake` | tag Platform at `0e675b4` or later; all consumers pin that tag; delete Canvas's adapter; a family check that the pins agree | Platform and all, M |
| S9 | Medium | E | **Platform cannot feed a child's standard input**: `ProcessSpec` offers the null device or inheritance. Git batch reads and ref updates need input, so moving off `popen` (backlog 17d, package 04, W6) keeps the temporary-file workaround. Fabric also lists a missing positional read | add an input file or pipe to `ProcessSpec`; decide `readAt` | Platform, S |
| S10 | Medium | F | **The link to the substrate's design is dead.** Fabric's AGENTS, DESIGN, RESUME and BACKLOG say the design is settled by Canvas `docs/reviews/2026-11-23-fabric-portal-store.md`; Squad and LlmEngine documents cite it too. Canvas removed it in `bc0955e` (2026-11-25). The decisions and Fabric's budgets survive, rewritten, in [DECISIONS.md](../DECISIONS.md) section 5, and the original is in history at `bc0955e~1`; but D2 and D9 are no longer named by number, and Fabric's own documents do not hold what binds them | Fabric takes ownership: D1 to D11 and the budgets in its DESIGN.md; Canvas DECISIONS section 5 keeps Canvas's side and links there | Fabric, then links, M |
| S11 | Medium | F | Fabric RESUME says nothing is pushed (it is public, with merged pull requests); AGENTS says it "depends on no other Sub0 project" and also that it depends on Platform. The family map lists neither Platform, Perf, Fabric, Canvas, Squad nor LlmEngine, and no document defines the substrate | refresh both; add section 2 above to the family map | Fabric, `.github`, S |
| S12 | Medium | policy | **Canvas has no licence file** (only `protocol/` is MIT), so by default nobody else may reuse it. The substrate packages are MIT | owner decision 1 | owner, S |

### The build tooling

| ID | sev | lens | finding | proposed fix | owner, effort |
|---|---|---|---|---|---|
| S13 | Medium | C, D | **Five versions of "a module list the build enforces"**: Platform (flat modules, include check), Fabric and LlmEngine (layers, a library each, include check), Squad (layers plus whole-archive link proofs), Canvas (module graph, include and closure checks, area test and timing gates). The three `TestTiers`, `CheckTests`, `CheckLayers` and `Layers` files all differ. Canvas's version, added in `ab67a0a`, was written without looking at the others; its review should have | one shared implementation, data per repository (C6) | tooling home, L |
| S14 | Medium | C | **Canvas's new test labels break the family vocabulary**: `area-<module>`, where the CI strategy says `area:<name>`. Introduced by `ab67a0a` | rename to `area:<module>` (labels, the area gate, TESTING.md) | Canvas, S |
| S15 | Low | D | **Three copies of the JSON writer and parser helper** (Canvas 138 lines, Squad 105, Fabric 101, with different members). Fabric says to lift it when a third wants it; three exist | owner decision 4 | S |

## 4. Canvas's larger areas

| area | reusable mechanism inside | domain part | recommendation |
|---|---|---|---|
| store (926 lines) | the **fold**: reducer registry by `kind@version`, merge order, duplicate removal by writer, replay, checkpoint | items, layers, tags, links, `putLayer` | split into two modules here (`fold`, then `store`). A candidate for Fabric's `projection` only when something besides Canvas folds a log this way; Squad replays its journal by hand, which is the case to examine, not yet proof. Fix first: a checkpoint covers the core's state only, so a reducer's own state must add itself |
| inbox (433) | standing query plus cursor over a log | item filters | the cursor follows S2; the rest stays |
| query (762) | the envelope (S5) | the eight operations | factor the envelope now |
| claims (625) | leases with TTL and modes as data, folded from events | following blocks through renames and merges | stays. Not Platform's lease (a machine-wide OS file): a different problem; say so in both documents |
| source and git plumbing, revision index | a revisioned-document source with an explicit "unknown" | block history | stays. The second source (`Canvas`) already proves the seam. Its I/O waits on S9 |
| protocol and block table | `sub0protocol` frames (MIT, same-architecture, live) | block records | stays. Say in Fabric W3 whether live projections use these frames or its own, before it adds a third framing |
| replies, edits, outline, turn control, blocks | what a model reads and writes | Canvas and Squad | stays: Squad is the second consumer and links the library |
| block index, content ids, hunks, resolver, anchors | content identity over revisions | the product | stays (internals not reviewed here) |
| sessions and views | | the product | stays (internals not reviewed here) |
| `tools/platform-id.mjs`, `tools/k0/env.mjs`, `bench/rng.hpp` | machine facts, fixed random stream | | stay until a second repository needs them |

## 5. Canonical decisions

| # | topic | decision | from |
|---|---|---|---|
| C1 | the log contract | one: Fabric's. Canvas's `Log` becomes an adapter; the contract suite lives with the contract | S1, S4 |
| C2 | cursors | one per-writer cursor and one text form, decided before package 07 | S2 |
| C3 | the durable event file | one format, Fabric's; a one-off converter for existing `canvas-events-1` files, no compatibility reader | S3 |
| C4 | the envelope | one module for versioned requests, errors, paging and budgets; `query-1`, `review-1` and Fabric W3 are users | S5 |
| C5 | pins and releases | every substrate package is tagged; consumers pin tags; the same tag across the family | S7, S8 |
| C6 | structure checks | one implementation of module list, include check, link closure, tier and area labels, with Canvas's as the starting point and Squad's and Platform's rules folded in; each repository keeps only its list. Labels `area:<name>` | S13, S14 |
| C7 | design authority | Fabric owns the substrate's log design; the family map owns what the substrate is | S10, S11 |

**Correctness defects first:** S2 (events can be lost to an inbox; known and pinned by a test), then S4's missing writer lock.

**Redundancy removed when the plan is done:** two logs to one; two codecs to one; two cursors to one before the second is written; three protocol envelopes to
one; five structure checkers to one; two Platform pins to one.

## 6. Ordered plan

| wave | work | repository | gate |
|---|---|---|---|
| 0 now, small | S14 labels; S11 and S10 documents; S8 tag Platform and align pins; S7 waits for wave 1 | Canvas, Fabric, Platform, `.github` | every repository configures and passes with the tag |
| 1 contracts, **before agent-review 03, 05, 07** | C1 contract suite in Fabric run by `MemoryLog`; C2 decision; C4 envelope factored in Canvas (bytes and metrics unchanged); S6 shared vectors; then tag Fabric v0.1.0 | Fabric, Canvas | one suite, both implementations |
| 2 adoption | agent-review 03 and 04 on the shared suite (git-ref store: see decision 3); `app/` on Fabric's store with the converter (C3); S9 | Canvas, Platform | golden bytes, the round on one clone |
| 3 second consumers | Squad's journal behind an option (its phase "alongside"; its plan already waits for Fabric's protocol and transports, and Squad first has to take Canvas v0.5.0, which it does not compile against); Sub0Log adapter | Squad, Fabric | Squad's journal tests unchanged |
| 4 tooling | C6: extract the shared structure checks; Perf row selection for the area timing gate | tooling home | all five repositories on it |

Waves 0 and 4 touch build files only and can run beside the others.

## 7. Owner decisions

1. **A licence for Canvas.** Recommend MIT, matching the substrate. Without one, nothing in Canvas outside `protocol/` is reusable by anyone else.
2. **Where the shared structure checks live** (C6). Recommend the family `.github` repository's `tools/`, beside `local_ci.py`, fetched for tooling only as Perf
   is. Perf is the other arm: it would sit with the area timing gate, but a repository with no benchmarks would then fetch performance tooling for an include check.
3. **Git-ref store: `app/` first (today's provisional choice) or Fabric first.** The evidence has changed since it was taken (S1, S3, S9). Recommend: still build it
   for Canvas's user now, but against Fabric's contract and record codec from its first line, so the W6 move is a file move. Without wave 1, build it in Fabric.
4. **The JSON helper.** Recommend leaving three copies until C6 is done: about 100 lines each, and sharing them means a new dependency edge for little gain.
   Platform is an operating-system layer and should not gain simdjson.

## 8. Second pass: the contracts settled (2026-11-30)

The owner agreed section 7's four recommendations ([DECISIONS.md](../DECISIONS.md) section 11). The contracts now live in Sub0Fabric's
[CONTRACTS.md](https://github.com/CraigHutchinson/Sub0Fabric/blob/main/docs/CONTRACTS.md), with its modules' responsibilities, and the plan of section 6 with owners and finish tests in its
[BACKLOG.md](https://github.com/CraigHutchinson/Sub0Fabric/blob/main/docs/BACKLOG.md). Writing the contract as code and running it changed this review:

| # | what changed |
|---|---|
| C2 | **Wrong as written.** "One cursor and one text form" joined two things. `cursor-1` is a position in one store; `frontier-1`, the highest lamport seen per writer, is what an acknowledgement records. One writer's shared and private stores have separate positions, and a conversion voids positions |
| S16 (High, found by the suite) | Sub0Fabric's refused batch left its earlier records buffered, and the next append wrote them. Fixed there |
| S17 (Medium, found by the suite) | A Fabric cursor ahead of its store read as empty, so later records would be passed over. Fixed there |
| S18 (Medium, from reading, confirmed by test) | Fabric's folder names kept upper case, so two writers could share a folder where case does not count. One encoding now names folders and refs |
| S19 (High, design) | The planned git ref log's compare-and-swap guards one ref. One writer's two stores need one lock, or two processes can stamp one lamport value; and a reader of both needs a consistent cut, or its frontier can cover an event it never saw. Both are now in the contract and in packages 04 and 06 |
| order | Per-writer acknowledgement (package 07) now precedes the review commands (05), and the envelope is a package of its own (01) |

Not done by this pass: the envelope module, Canvas's logs behind the suite, the git ref store, a Sub0Platform tag, a Sub0Fabric tag.

## 9. Progress

Status is in [BACKLOG.md](../BACKLOG.md) item 20, its one home.
