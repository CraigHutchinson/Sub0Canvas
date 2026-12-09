# Plan: block identity

Open work only. Each item names the test to see failing first.

| # | item | test first | depends on |
|---|---|---|---|
| P1 | Full agreement: the same id for a block however deep a replay starts (spec S50), perhaps one of several mechanisms a repository's config chooses | `snapshot --history 2` gives `two` the id the whole history gives it | [identity modes](../../sessions/identity-modes.md), a dedicated review |
| P2 | Save and load an index, so ids and retired records outlive a process and replay checkpoints persist | load a saved index and an edit gives the events the live one gives | a format decision |
| P3 | Reach 200 B a block (the event log behind a cursor, compact ids and signatures) and replace the merge pass over live blocks (R-SCALE-4) | the `perf/metrics.json` expected failure passes | a public `Block` change that consumers read |
| P4 | A horizon for retired records and a sweep for bodies | a record past the horizon is gone and its id is not reused | capture-and-lifetime CL3 |
| P6 | Recognise each language's comments when comparing bodies (spec S18) | two Python functions differing only in `#` comments compare as equal | the provider telling the index where comments are |
| P7 | Pin what is still untested: the two S10 restrictions the spec names (a retired id looked for only in the same file after a change of reader; a held id never revived by similarity alone), and the path, signature and uncommitted cases of S50 | one assertion per rule that fails when the rule is removed | none |
| P10 | A revival policy a repository can choose, and an explicit move or break a person or tool states (today: from another file a similar body is required; in the same file a name and signature are enough) | a stated move keeps an id that the rules would lose | [identity modes](../../sessions/identity-modes.md) |

Order: P7. P1 and P10 wait on their review. P2 to P4 wait on their decisions or briefs.
