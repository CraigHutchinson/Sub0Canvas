# Follow-up session: capture everything, and give it a lifetime

Backlog: item 1, needed by F1. What is built and what is left: [RESUME.md](../RESUME.md) and [BACKLOG.md](../BACKLOG.md); the as-built notes below are the design record.

## Goal
As the backbone, the canvas can capture every step a consumer takes, including model requests and replies, and can later remove an area, a task or a project's
logs and layers cleanly. Owner (2026-12-02): consumers capture by default; the layout and cleanup are iterated now, before more is built on them.

## Proposed

| # | Piece | Rule |
|---|---|---|
| L1 | **Scope** | a document or log segment belongs to one scope: project, run, task, attempt. Scopes nest |
| L2 | **Segments** | one segment (a file or a ref, as the backend frames it) per scope and writer; cleanup deletes whole segments and never rewrites one |
| L3 | **Bodies by content id** | large payloads are stored once, split per message, by the content id of their uncompressed bytes, and named by events; unreferenced ones are swept after segments go |
| L4 | **Retention class** | `layerMeta` and segment headers name it: record, artefact, scratch; policy is data, and the default keeps everything |
| L5 | **Removal is recorded** | the parent scope gets an event naming what went and why; a reader says "removed", never "missing" |
| L6 | **Reachability** | a segment or body that a kept item, claim or deep link refers to is reported before it is removed; a held scope is refused |
| L7 | **Dry run** | every cleanup can list what it would remove, with its logical and stored size |

A promotion step copies what must outlive a scope (a verdict, a decision) to its parent before the scope can be dropped.

## Work

| # | Item | Test seen failing first |
|---|---|---|
| CL1 | Segment header with scope, class and sealed state; a duplicate (writer, lamport) with different content is refused | the header round-trips, and one without the fields reads as class record, not sealed; the differing duplicate is refused, not dropped |
| CL2 | Content-addressed body store beside the log | the same body put twice is stored once and read back by id |
| CL3 | Scope removal with its record, dry run and refusal of a held or referenced scope | removing an attempt leaves its parent readable and saying what went |
| CL4 | Hidden tags and removal apply to `events` and the viewer (with FD12) | a removed layer shows as removed |
| CL5 | Post-run archive: copy a sealed scope's segments and bodies, with a manifest of content ids and sizes, into an archive that can be read back; removing the live copy is CL3's job | the run and its parent's cross-scope events replay identically from the archive; a body shared with a kept scope is copied, not moved; an interrupted archive leaves nothing that looks valid (temporary name, verified, then renamed); an unsealed segment is refused |

CL1 and CL2 come before F1 writes much data. CL3 and then CL5 follow.

**CL1 as built (2026-12-02):** `FileLogHeader` states `scope`, `class` and `sealed`; a member at its default is not written; `FileLog::open` refuses a sealed
log. `Store::conflicts()` counts a different event under a seen writer and lamport; the first delivery stays. **Not covered:** a store without retained events
and the part before a restored checkpoint cannot compare. The git-ref segment header has none of the three fields. Directory log sealing is covered under CL5.

**CL2 as built (2026-12-02):** `BodyStore` (`put` gives the content id, `get` reads it back) with `MemoryBodyStore` in the library and `FileBodyStore` in the
application: one uncompressed file a body, written under a temporary name and renamed; a damaged body is withheld, and putting it again repairs it. The [saved transcript reader](../QUERY.md#saved-transcripts) serves body references
from authorized control items. Body sweeping, automatic reachability and disk durability of puts remain open.

**CL3, first slice, as built (2026-12-02):** scope `p/r1/a1` is the directory `<root>/p/r1/a1`, one `.ndjson` a writer, nested scopes beneath. `planScopeRemoval`
(library, pure) refuses a live claim by a writer of the scope, a subject or claimed item the scope shares with a kept one, and a kept item linking into it.
`app::planRemoval` is the dry run. `app::removeScope` requires a sealed scope and a quiescent directory root, including retained writers whose events
can affect reachability. It records `scope.removed@1` in the parent before deletion and reuses that record on retry. A root, an unsafe name, an
unaccounted file or hidden directory, and a mismatched header are errors. Body sweeping, promotion, a git-ref implementation and viewer removal
state remain open. Each plan currently reads all segments under the root. **Provisional:** a link out of the removed scope to a
kept item does not refuse.

**CL4, store query slice:** `events` with `source: store` withholds records for hidden subjects, links to hidden items, and changes to hidden tags.
The query keeps its underlying log position even across pages of withheld records. The changes provider, removal state and viewer reconciliation remain open.

**CL5, directory archive (2026-12-04):** `app::sealScope` rewrites each header as sealed, keeping the event lines byte for byte. `app::archiveScope` copies
a sealed scope into a directory: its segments, `parent.ndjson` (other scopes' events on its subjects), the bodies the caller names, and `manifest.json`
(`canvas-archive-1`, each file's content id and size). The reader checks the manifest against the entire regular-file inventory, the body names against
their content ids, and each log against its expected scope. Logs must be sealed and complete, including `parent.ndjson`. The writer flushes the files,
verifies a unique staging directory, and renames it to publish the archive. On POSIX it syncs that directory tree before the rename and syncs the
destination's parent afterward. For power-loss durability use an already durable parent directory. Windows flushes the files through Sub0Platform.
Directory-entry durability on Windows and a shared Sub0Platform directory sync API are follow-up work.
Scoped writers use `FileLog::openScoped`. They open under the directory root's admission lock and hold only their own segment lease
while appending. Sealing takes all leases in the subtree before writing a persistent closure marker. The marker rejects new writers and descendants,
survives removal, and lets a retry finish a partially sealed scope. Archiving shares the admission lock with sealing and removal. The caller still
lists body ids. The archive must be outside managed scope roots so it cannot re-enter the live event stream.

The native CLI exposes `sub0canvas scope seal ROOT SCOPE`, `sub0canvas scope archive ROOT SCOPE DESTINATION [--body ID]... [--snapshot FILE]`, and
`sub0canvas scope verify ARCHIVE`. To replay elsewhere, `sub0canvas scope events ARCHIVE` exports verified NDJSON in Canvas merge order.
A `git bundle` form remains open.

**Measured before moving a consumer's capture onto bodies (2026-12-02):** one run, 146 captured calls, 3.8 MB. Storing each whole message once would save about
10% within a job and 15% across the run, so the repetition the compression figures below suggested is mostly *within* differing messages, not whole repeats.
**Provisional:** capture stays self-contained records; it moves to bodies only when a reader needs them by id or size matters.

## Compression and archives (owner's question, 2026-12-02; Opus review)
The owner raised an archive backend with compression, and said disk space is not a concern for now. **Provisional:** no archive as the live store. A live
segment stays plain append-only NDJSON: a killed writer keeps its finished records, writers share no index or lock, removal stays whole-segment, and readers
and scripts see plain bytes. A single container or a live zip loses at least one of these.

Measured on one consumer's run data: gzip per file 3.9 to 4.3 times, LZMA per file 4.5 to 6.5, LZMA over all files together 9 to 16. The samples are small.
The extra from compressing together suggests repetition across records (each captured call repeats its conversation), which storing each message once by
content id was expected to remove without a compression library (measured since, above: only a small part).

Reserve now, because they are costly to change later:
* a content id is of the uncompressed bytes; compression never changes an id;
* bodies are split per message, not one whole request;
* a segment header states its framing and whether it is sealed; only a sealed segment may be re-framed, and nothing live is compressed;
* positions count records, never bytes, and checkpoints use `frontier-1`;
* readers go through the log interfaces or an export, never the files.

Deferred: the codec, when to seal and compress, packing the body store, cold archives. A new compression library needs the owner's approval; a git-ref
backend already stores compressed objects.

## Owner's decisions (2026-12-02)
Keep it lean; the canvas store comes before other work; support archiving after a run. So CL1 and CL2 are next; the archive is made after a run, never as the live store.

**Provisional:** the archive starts with no new dependency: a verified directory, or a `git bundle` where git is already in use. The core does no I/O and
runs no archiving tool.

**First slice:** CL1's two tests, in the file log and store tests; then CL2 as a pure body-store interface with a memory implementation beside `contentId`, a
file implementation in the application, and a test that puts a body twice, stores it once and reads it back.

## To settle
Where the segment reader lives against Sub0Fabric's store contract (item 20); whether compaction (a summary replacing a segment) is ever wanted. Provisional:
the contract is offered to Fabric, and there is no compaction.

## Done means
The CL tests pass; DECISIONS.md records the lifetime rules; the consumer's audit (Sub0Squad `docs/sessions/traceability-f1.md`) has a home for every record.

## Corrections (Opus review, 2026-12-02): settle these before CL1
* **Removal must not change what is kept.** Claims settle in merge order, and item, link and `block.carry` events in a child can act on parent subjects. So
  cross-scope events are written to the parent's segment, and only a closed scope with no live claim is removed. CL3's test: the parent replays identically.
* **A writer id is unique per segment** (per process). Replay drops a duplicate silently today, so a duplicate with different content is refused.
* Checkpoint positions and subscription cursors count in merge order: they need per-writer frontiers, or removal invalidates them.
* **To reconcile with DECISIONS:** a segment is per writer per document (a git ref) and segments belong to Fabric; the core does no I/O. Removing a ref frees
  nothing until collection, and a pushed ref cannot be recalled. Bodies are named by `contentId`.
* **People are never captured by default:** activity events come only from workers; a person's presence is never logged and where they looked is not recorded.
* A scope is needed before any run exists (the new-project panel's conversation).
