# Folding and outlining: the work packages

The remaining folding work, in order. Design: [FOLDING.md](../../FOLDING.md) (coherence steps in 14, hard and soft blocks in 15) and
[BLOCK_DISCOVERY.md](../../BLOCK_DISCOVERY.md) 7.10; decisions: [DECISIONS.md](../../DECISIONS.md) 12; requirements: R-FOLD in
[REQUIREMENTS.md](../../REQUIREMENTS.md).

Start one with: "Read `docs/sessions/folding/<file>.md` and do it." Each package is one or more changes, each green on `ctest --preset quick`.
[sessions/README.md](../README.md) gives the workflow. A finished package has its brief deleted and its row removed in the same change.

| order | package | needs | model |
|---|---|---|---|
| 1 | [01-wrong-writes.md](01-wrong-writes.md): E1 to E8, wrong writes and claim gaps; E1 also breaks the file bound | none | Sonnet; an Opus review of E1's framing rule |
| 2 | [02-treesitter-default.md](02-treesitter-default.md): the new Python provider becomes the default; `indent@3` and its leftovers go | none | Sonnet; an Opus review of the design |
| 3 | [03-folding-coherence.md](03-folding-coherence.md): C1 to C8, one folding model | 02 before C3 | Sonnet |
| 4 | [04-edit-bounds.md](04-edit-bounds.md): hard file and folder bounds; the virtual-block rule | 01 | Sonnet; the owner's three answers first for the virtual case |
| 5 | Later slices: F4 (budget), O2, F5 to F8 ([FOLDING.md](../../FOLDING.md) 9, 11, 13.3); the many-writers backbone steps in Sub0Squad | 03 | brief when reached |

## Questions open for the owner

The three of FOLDING.md 15 (virtual blocks), and the choices of 14.4, which stand at their defaults until answered.

## Environment and constraints

[AGENTS.md](../../../AGENTS.md). Sub0Squad builds from this checkout: push here first, then read both CI runs.
