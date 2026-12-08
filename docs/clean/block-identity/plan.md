# Plan: block identity

Open work only. Each item names the test to see failing first.

| # | item | test first | depends on |
|---|---|---|---|
| P1 | The same commit must give the same ids however the replay is reached (spec S3). Options: (a) `snapshot` and the history replay pass the commit as the birth revision, so blocks born inside both windows agree; (b) also replay from where each block was born, so all agree; (c) state that ids are local to one replay and give consumers another handle. (a) changes ids these outputs produce: review anchors store them, and would re-derive from their revision and line when carry fails. Recommended (Opus review): (a), with each later commit's id as the birth revision and the starting state left as it is, so what already agrees keeps agreeing; state the rest as (c); (b) after P2 | `snapshot --history 2` and `--history 3` give one id to a function born in the newest commit | **owner decision** |
| P2 | Save and load an index, so ids and retired records outlive a process and replay checkpoints persist | load a saved index and an edit gives the events the live one gives | a format decision |
| P3 | Reach 200 B a block (the event log behind a cursor, compact ids and signatures) and replace the merge pass over live blocks (R-SCALE-4) | the `perf/metrics.json` expected failure passes | a public `Block` change that consumers read |
| P4 | A horizon for retired records and a sweep for bodies | a record past the horizon is gone and its id is not reused | capture-and-lifetime CL3 |
| P5 | One ordered "apply a change" call in the library, so a caller cannot update in the order that loses a move (spec S14); `app/sub0canvas.cpp` and `revision_index.cpp` each order it themselves | the move test through the library with the destination listed first | none |
| P6 | Recognise each language's comments when comparing bodies (spec S18) | two Python functions differing only in `#` comments compare as equal | the provider telling the index where comments are |
| P7 | Pin the rules marked `built, no test` (S3, S5, S8 and S9 details, S10 restrictions, S11 event, S14, S15 history order, S18 to S20, S22 second step, S29, S33, S34, S36, S30, S31, S37, S38 threading, S41, S45, S49) | one assertion per rule that fails when the rule is removed | none |
| P8 | Hunks of a path git quotes (spec S45) | a path with a tab or quote has spans | none |
| P9 | Follow a merge chain of any length (spec section 10) | the first of 17 merged blocks resolves | none |
| P10 | A retired id comes back by signature and name with no look at the body, from any file, so an unrelated `int main()` inherits a deleted one's items. Options: require some similarity across files, or only the same file | a different `main` in another file gets a new id | **owner decision** |
| P11 | A changed line in a block whose collapsed text is the same is counted in `diffHunks` and shown on no event | a whitespace-only edit's span is on an event, or is not counted | none |

Order: P1, then P5 and P7. P2 to P4 wait on their decisions or briefs.
