# Follow-up session: wrong writes, claim gaps and folding coherence

Backlog: "The edit path and claims" (E1 to E8) and "Folding" in [BACKLOG.md](../BACKLOG.md). Design: [FOLDING.md](../FOLDING.md) section 14; how source is
outlined: [BLOCK_DISCOVERY.md](../BLOCK_DISCOVERY.md).

## Goal

Stop the library writing something other than what a reply meant, then make folding one model. Not in scope: F4 and later slices, and performance (a later milestone).

## Left

In this order; each starts with its named test seen failing, because most faults were found by reading and are not yet reproduced.

1. **E1**, content lines read as reply markers. It needs a framing rule first (verbatim, or the reply refused): write it as a decision record and have an Opus
   agent review it.
2. **E2** and **E3** (the wrong function replaced; a range replaced in part), then **E4** (two writers in one region), then E5 to E8.
3. The rest of **C1**, then **C2** to **C8** (FOLDING.md 14.3). Section 14.4's choices stand at their defaults unless the owner says otherwise.
4. Sub0Squad's part, named at the end of the backlog's edit-path section.

## Done means

Each E and C test passes, its entry has left the backlog, the sections of FOLDING.md it changes agree with the code, and Sub0Squad's whole suite is green
against the result.

## Environment and constraints

[AGENTS.md](../../AGENTS.md). Sub0Squad builds from this checkout: push here first, then read both CI runs.
