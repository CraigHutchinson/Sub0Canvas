# Plan: views and extensions

Open work only. Each item names the test to see failing first.

| # | item | test first | depends on |
|---|---|---|---|
| P3 | Decide the pixel bound (S24): a depth or pixel cap in `view-spec-1`, or document nesting depth as the author's choice. A cap is a contract change, so it needs a version decision | a 100-deep chain is refused or clipped as decided | owner decision |
| P5 | Give the block requirement identifiers in REQUIREMENTS.md that cite these rule numbers, and move the viewer-side ones out of the brief | the requirements table cites S-numbers; no rule has two homes | provenance removal ledger |
| P6 | Extension script with isolation and agentic self-extension (backlog item 21): design first. Not before the squad's first-party extension needs it | a design doc is accepted; no code | owner |
| P7 | Commands in views (FD6), link health (FD9), cross-document anchors (FD11): each extends this contract (a new schema version or renderer) and is its own block-level change | per the front-door brief | FD6, FD9, FD11 |
| P8 | Settle the contract's home with Fabric W7 (D1) | agreement recorded in DECISIONS section 9 | Fabric W7 |
| P10 | Viewer-level tests for S15, S18 (`present`), S26 and S32 | each seen failing when its behaviour is removed | none |
| P9 | Cosmetic: the empty graph and the right edge carry one extra column gap; trim or document as margin | a layout width test | none |

Remaining no-test rules (not yet a plan item because each needs a viewer fixture): S15 graph registration only where loaded, S18 rendering of `present`, S26 the unavailable-page heading, S32 a pin holding its contributions. They become item P10 below.

Order: P5, then P10; P3, P8 and P6 wait on decisions; P7 follows its own briefs.
