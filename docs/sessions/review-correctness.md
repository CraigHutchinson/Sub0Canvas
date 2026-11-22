# Follow-up session: canvas rebasing and bounded snapshots

Status: open (written 2026-11-22). Backlog: phase 1 correctness repairs. Requirements: R-CAN-4 and R-FMT-1 in [REQUIREMENTS.md](../REQUIREMENTS.md); snapshot work precedes V0 in [PLAN.md](../PLAN.md).

## Goal

Fix the correctness issues found in the broad repository review before release and before V0 builds on snapshots. Preserve the existing public contracts and keep unrelated feature work in its existing briefs.

## What is known

* Canvas::apply stores a transaction as the envelope of its operations. A stale edit in the unchanged gap between two operations is rejected, despite R-CAN-4. Any representation change must preserve conflict detection and shifts through successive revisions; the existing public log describes one entry per transaction.
* sub0canvas snapshot leaves a previously loaded file in later turns when its new blob is too large or binary and readBlobs omits it. That makes old text appear to belong to the new commit.
* The snapshot file limit is checked before deletions are applied. At capacity, deleting a file and adding another in the same commit can leave the new file absent even though a slot becomes free.

## Steps

1. Reproduce each issue in focused tests. Check disjoint operations with different line-count deltas, stale overlapping edits, and rebasing through more than one subsequent revision.
2. Correct rebase bookkeeping without silently applying an overlapping edit; retain meaningful transaction-level history and document any necessary contract change.
3. Reconcile snapshot membership against each commit: handle deletions before capacity decisions; remove or explicitly represent files whose current blobs cannot be included, and report omissions. Check subsequent recovery when a file becomes eligible again.
4. Use a temporary git repository to test every emitted turn for an oversized or binary transition and for delete-plus-add at the file limit. Verify the commit, file text, blocks and omission reporting agree.
5. Run the appropriate C++ and viewer tests, update the requirements and status if needed, and record the outcome here.

## Done means

* A stale edit in an unchanged gap applies at the correct location; actual overlaps are refused with the conflicting revision and author.
* No snapshot turn presents old text as a later commit's file; available capacity is used after a deletion, and excluded files are reported.
* Regression tests cover these cases and the existing quick and viewer suites pass, or any environmental limitation is reported.

## Environment and constraints

Follow [AGENTS.md](../../AGENTS.md): no downloads without approval; commit own changes on main and confirm before pushing. Keep snapshot format compatibility and the existing session briefs in view.
