# Follow-up session: hard and soft blocks

Design: [FOLDING.md](../../FOLDING.md) section 15; requirements R-FOLD-29 and R-FOLD-30.

## Goal

A contiguous edit cannot cross a folder or file block; blocks inside a file stay freely editable. Do not make functions or classes into guards.

## Left

1. After E1 (package 01): a test over every edit form that no content can reach a second file (`file-bound-holds-against-content`), and a refusal that names the
   bound.
2. Write the rule into the many-file view's design before F8 builds it: folder, file and run lines are never inside an edit's range.
3. The virtual case at its provisional rule (FOLDING.md 15), built with F6 (volatile regions): the bound is checked where `applyWithinClaims` checks regions
   today, so there is one place that refuses and one place to change.

## Done means

R-FOLD-29's tests pass; R-FOLD-30 is built with F6, or its brief moves to F6's.
