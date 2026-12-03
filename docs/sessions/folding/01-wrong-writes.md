# Follow-up session: wrong writes and claim gaps

Backlog: "The edit path and claims" (E1 to E8) in [BACKLOG.md](../../BACKLOG.md).

## Goal

Stop the library writing something other than what a reply meant. Not folding's model (package 03).

## Left

Each starts with its named test seen failing, because the faults were found by reading and are not reproduced.

1. **E1**, content lines read as reply markers. It needs a framing rule first (verbatim, or the reply refused): write it as a decision and have an Opus agent review
   it. It also breaks the file bound (R-FOLD-29).
2. **E2** and **E3** (the wrong function replaced; a range replaced in part), then **E4** (two writers in one region), then E5 to E8.
3. The other half of the old L0 item: a `SYMBOL` edit that matches no block must not append a duplicate when the outline is partial or a declaration of that name
   exists (test `symbol-nested-def-refused`).
4. Sub0Squad's part, named at the end of the backlog's edit-path section.

## Done means

Each E test passes, its entry has left the backlog, and Sub0Squad's whole suite is green against the result.
