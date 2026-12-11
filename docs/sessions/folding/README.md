# Folding and outlining: the work packages

The remaining folding work, in order. Design: [FOLDING.md](../../FOLDING.md) (coherence steps in 14, hard and soft blocks in 15) and
[block discovery design](../../clean/block-discovery/design.md) D5; decisions: [DECISIONS.md](../../DECISIONS.md) 12; requirements: R-FOLD in
[REQUIREMENTS.md](../../REQUIREMENTS.md).

Start one with: "Read `docs/sessions/folding/<file>.md` and do it." Each package is one or more changes, each green on `ctest --preset quick`.
[sessions/README.md](../README.md) gives the workflow. A finished package has its brief deleted and its row removed in the same change.

| order | package | needs | model |
|---|---|---|---|
| 5 | F4 (budget), O2 and F5 (policy) in [FOLDING.md](../../FOLDING.md) sections 9 and 13.3 | coherence | brief when reached |
| 6 | [06-volatile-regions.md](06-volatile-regions.md): volatile regions and their provisional write bound | F5 | brief when reached |
| 7 | [07-scratch-blocks.md](07-scratch-blocks.md): scratch blocks and their creation records | F6; its view card needs F8 | brief when reached |
| 8 | F7 and F8, including [08-workspace-surface.md](08-workspace-surface.md) and structural edit ranges | F4–F6 | Astra-reviewed workspace design |

**Also with the coherence work:** R-FOLD rows still marked open name tests that do not exist, some in slices that have landed (F1 to F3). For each, write the
test or name the one that covers it, then set its status in [REQUIREMENTS.md](../../REQUIREMENTS.md).

## Questions open for the owner

None block the work. Scratch blocks have three, with defaults (FOLDING.md 16). The virtual-block rule (FOLDING.md 15) and the choices of 14.4 are open and taken at their defaults until the owner says otherwise.

## Environment and constraints

[AGENTS.md](../../../AGENTS.md). Sub0Squad builds from this checkout: push here first, then read both CI runs.

[Summary levels across the Canvas](09-summary-levels.md) covers the remaining shared projection and preset migration.

## Records moved out of FOLDING.md

- [regionview-review.md](regionview-review.md) — the sixteen `regionView` defects F0 fixed, with status (was FOLDING.md section 2; moved 2026-12-11, P2-A4).
- [prior-art.md](prior-art.md) — folding prior art searched 2026-12-02 (was FOLDING.md section 10; moved 2026-12-11, P2-A4).
