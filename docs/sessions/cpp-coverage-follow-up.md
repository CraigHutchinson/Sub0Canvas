# Follow-up session to close C++ coverage gaps

Backlog item 3 and the receiving checks for B1–B4, G1/S2, V1–V3 and Fabric W3–W6. Findings and the existing test evidence are in the
[C++ coverage audit](../TESTING.md#c-coverage-audit-2026-11-28).

## Goal

Close the currently reproducible correctness gaps and make each planned backend claim observable in a small receiving scenario.

## Left

| Before | Acceptance case |
|---|---|
| Core input and event log changes | Add the invalid-input and failed-append cases from the audit. Use a fault-injecting log and an independent expected replay. |
| V1 and Fabric W3/W4 | Run the same query cases with an in-process native caller and the Web transport. Verify revision and scope parity, denied visibility, bounded responses, reconnect, and a slow reader. Compare each receiving view with one pinned snapshot. |
| V2 and Fabric W6 | Drive two offline writers through ingest, duplicate delivery, acknowledgement, restart and another sync. Test complete observations against paged deltas. An incomplete page must not close untouched items. Commit source progress only with the applied batch. Run the same correctness contract over directory, Git refs and any alternate store. |
| B3/V3 and collaboration | Exercise the merged-claim and guarded-write cases from the audit. Run one real author and reviewer round on this repository. A shifted exact address still edits the verified bytes, and ambiguous or stale evidence cannot grant authority. |
| D1/D2/D3 and E1 | Check hand-labelled spans, names, kinds and nesting across supported languages, incomplete text and parser migrations. Compare native and Web projections against those labels. Check that version changes report lost blocks. |
| G1/S2 and P0–P2 | Compare warm checkpoint plus tail with full replay on the same scoped history. Include a corrupt checkpoint, partial clone, a rename across the scope, branch merge bases and hand-checked block IDs. A native history consumer must distinguish unknown content from absence. Use the mirror's expected lineage and footprints to check change views. |
| Scale and release | Run the named scale profiles and the sanitizer and platform legs. Record line and branch coverage as test reach. The release checks still need the owned Sub0Squad recapture and the consumer A/B with zero verdict byte changes. |

## Done means

Each affected requirement points to a passing test or an explicit constraint and receiving case in its design slice. The tests fail when their core
invariant is deliberately broken. Production use of sync, write authority or transport follows the relevant acceptance case.

## Environment and constraints

Follow [AGENTS.md](../../AGENTS.md). Start with local fixtures and captured inputs. The design does not require a live service or downloads.
