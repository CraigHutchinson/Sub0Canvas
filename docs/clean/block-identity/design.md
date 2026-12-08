# Design: block identity

## Parts

| part | does |
|---|---|
| `block_index.cpp` | the record of each live and retired block, the matching rules, the event log, reconciliation, the index's JSON members |
| `hunks.cpp` | diff hunks into block-relative spans |
| `body_store.cpp`, `content_id.cpp` | bodies and texts named by content; other blocks' once captured |

Data flow: a caller gives a path and its text; the index asks [block discovery](../block-discovery/README.md) for the outline, matches it with what it held
for that path, then with retired blocks, records events, and keeps compact records. Old text is read back only when a rule compares bodies.

## Decisions

**D1. Match before and after, not the edit.** One set of rules serves every writer, a person's included. Rejected: following edit operations, which only the
library's own canvas could supply and which a git history does not have.

**D2. Signature, then name, then body.** A signature is exact and cheap; a unique name is next, since a change rarely renames and re-signs at once; similarity is
last because two short functions look alike. Rejected: similarity alone, which moves ids between near-identical blocks.

**D3. Retired ids are kept and can come back.** A function deleted and written again, or moved, keeps what was attached to it. The cost is that the record only
grows.

**D4. Birth ids, no counter.** Two replays of the same history agree without coordinating, and shards need none. Rejected: a counter (depends on the order of
everything before it) and random ids (differ between clones). What is there at a replay's start takes one shared seed, so replays of different depth agree on what neither moved nor re-signed between; a full agreement
needs the replay to reach each block's birth (spec S50, [brief](../../sessions/identity-modes.md)).

**D5. Hold, do not retire, when the reader changes.** The code is still there; retiring would orphan comments on an upgrade. Rejected: retiring, which gives one
end state at the cost of users' items.

**D6. A live block holds no text and no token set.** (A retired record keeps its tokens, and an index with no `TextSource` keeps each file's text.) A live record keeps a body hash, the signature line and a 128-bit token filter; text is read back through `TextSource`.
Rejected: keeping token sets, which cost about eight times the memory per block.

**D7. The index holds no clock and no file system.** The caller gives turns, revisions and text, so every decision can be replayed in a test.

## Costs

* A block costs 319 B of heap on a 10^5-line corpus; the aim is 200 B ([SCALE.md](../../SCALE.md) 6.3).
* A merge check passes over every live block, with a few bit tests each.
* A revive probe compares only retired blocks that share a rare token with the new one.
