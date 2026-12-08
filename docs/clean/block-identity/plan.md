# Plan: block identity

Open work only. Each item names the test to see failing first.

| # | item | test first | depends on |
|---|---|---|---|
| P1 | Full agreement: the same id for a block however deep a replay starts (spec S50), perhaps one of several mechanisms a repository's config chooses | `snapshot --history 2` gives `two` the id the whole history gives it | [identity modes](../../sessions/identity-modes.md), a dedicated review |
| P2 | Save and load an index, so ids and retired records outlive a process and replay checkpoints persist | load a saved index and an edit gives the events the live one gives | a format decision |
| P3 | Reach 200 B a block (the event log behind a cursor, compact ids and signatures) and replace the merge pass over live blocks (R-SCALE-4) | the `perf/metrics.json` expected failure passes | a public `Block` change that consumers read |
| P4 | A horizon for retired records and a sweep for bodies | a record past the horizon is gone and its id is not reused | capture-and-lifetime CL3 |
| P5 | One ordered "apply a change" call in the library, so a caller cannot update in the order that loses a move (spec S14); `app/sub0canvas.cpp` and `revision_index.cpp` each order it themselves | the move test through the library with the destination listed first | none |
| P6 | Recognise each language's comments when comparing bodies (spec S18) | two Python functions differing only in `#` comments compare as equal | the provider telling the index where comments are |
| P7 | Pin the rules marked `built, no test` (S5, S8 and S9 details, S10 restrictions, S11 event, S14, S15 history order, S18 to S20, S22 second step, S29, S33, S34, S36, S30, S31, S37, S38 threading, S41, S45, S49, S52) | one assertion per rule that fails when the rule is removed | none |
| P8 | Hunks of a path git quotes (spec S45) | a path with a tab or quote has spans | none |
| P9 | Follow a merge chain of any length (spec section 10) | the first of 17 merged blocks resolves | none |
| P10 | A revival policy a repository can choose, and an explicit move or break a person or tool states (today: from another file a similar body is required; in the same file a name and signature are enough) | a stated move keeps an id that the rules would lose | [identity modes](../../sessions/identity-modes.md) |
| P11 | A changed line in a block whose collapsed text is the same is counted in `diffHunks` and shown on no event | a whitespace-only edit's span is on an event, or is not counted | none |

Order: P5 and P7. P1 and P10 wait on their review. P2 to P4 wait on their decisions or briefs.
