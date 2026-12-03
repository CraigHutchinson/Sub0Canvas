# Follow-up session: folding as one model

Backlog: "Folding" in [BACKLOG.md](../../BACKLOG.md). Design: [FOLDING.md](../../FOLDING.md) section 14.

## Goal

Make folding one model: one source, target, address, level, request, policy, budget, row and echo rule. Not in scope: F4 and later slices, and performance.

## Left

The rest of **C1**, then **C2** to **C8** (FOLDING.md 14.3), each starting with its named test seen failing. **C3** (one target tree) comes after package 02, which
removes one of the two providers it would otherwise have to join. Section 14.4's choices stand at their defaults unless the owner says otherwise.

## Done means

Each C test passes, the sections of FOLDING.md it changes agree with the code, and Sub0Squad's whole suite is green against the result.
