# Follow-up session: capture everything, and give it a lifetime

Status: brief and design, 2026-12-02; nothing is built. Backlog: item 1, needed by F1.

## Goal
As the backbone, the canvas can capture every step a consumer takes, including model requests and replies, and can later remove an area, a task or a project's
logs and layers cleanly. Owner (2026-12-02): consumers capture by default; the layout and cleanup are iterated now, before more is built on them.

## What the library has today
An append-only event log and layers. Claims expire and block ids are retired. There is **no lifetime for recorded data** and no way to drop part of a log.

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
| CL1 | Segment header with scope and class; reading a document from several segments | two segments replay as one log, in lamport order |
| CL2 | Content-addressed body store beside the log | the same body put twice is stored once and read back by id |
| CL3 | Scope removal with its record, dry run and refusal of a held or referenced scope | removing an attempt leaves its parent readable and saying what went |
| CL4 | Hidden tags and removal apply to `events` and the viewer (with FD12) | a removed layer shows as removed |

CL1 and CL2 come before F1 writes much data. CL3 can follow.

## Compression and archives (owner's question, 2026-12-02; Opus review)
The owner raised an archive backend with compression, and said disk space is not a concern for now. **Provisional:** no archive as the live store. A live
segment stays plain append-only NDJSON: a killed writer keeps its finished records, writers share no index or lock, removal stays whole-segment, and readers
and scripts see plain bytes. A single container or a live zip loses at least one of these.

Measured on one consumer's run data: gzip per file 3.9 to 4.3 times, LZMA per file 4.5 to 6.5, LZMA over all files together 9 to 16. The samples are small.
The extra from compressing together suggests repetition across records (each captured call repeats its conversation), which storing each message once by
content id would remove without a compression library.

Reserve now, because they are costly to change later:
* a content id is of the uncompressed bytes; compression never changes an id;
* bodies are split per message, not one whole request;
* a segment header states its framing and whether it is sealed; only a sealed segment may be re-framed, and nothing live is compressed;
* positions count records, never bytes, and checkpoints use `frontier-1`;
* readers go through the log interfaces or an export, never the files.

Deferred: the codec, when to seal and compress, packing the body store, cold archives. A new compression library needs the owner's approval; a git-ref
backend already stores compressed objects.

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
