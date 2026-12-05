# Plan: views and extensions

Open work only. Each item names the test to see failing first.

| # | item | test first | depends on |
|---|---|---|---|
| P1 | Make `layoutGraph` tolerate a null or non-record `links` entry (S25), or state the precondition at its top | `layoutGraph` fed `links: [null]` returns instead of throwing | none |
| P2 | Pin the layout guarantees at layout level: a unit test file for `layoutGraph` alone (duplicate ids, self-containment, empty window, 100-deep nest, a hostile key such as `__proto__`) | the cases pass; removing the guard for each makes one fail | none |
| P3 | Decide the pixel bound (S24): a depth or pixel cap in `view-spec-1`, or document nesting depth as the author's choice. A cap is a contract change, so it needs a version decision | a 100-deep chain is refused or clipped as decided | owner decision |
| P4 | Add tests for the rules marked *built, no test* in the spec (S2, S3 remainder, S4 remainder, S5 limits, S7 default, S8, S9 edges, S10, S15 graph registration, S17 limits, S18 tones, S26 heading, S32 pin) | each seen failing when its check is removed | none |
| P5 | Give the block requirement identifiers in REQUIREMENTS.md that cite these rule numbers, and move the viewer-side ones out of the brief | the requirements table cites S-numbers; no rule has two homes | provenance removal ledger |
| P6 | Extension script with isolation and agentic self-extension (backlog item 21): design first. Not before the squad's first-party extension needs it | a design doc is accepted; no code | owner |
| P7 | Commands in views (FD6), link health (FD9), cross-document anchors (FD11): each extends this contract (a new schema version or renderer) and is its own block-level change | per the front-door brief | FD6, FD9, FD11 |
| P8 | Settle the contract's home with Fabric W7 (D1) | agreement recorded in DECISIONS section 9 | Fabric W7 |
| P9 | Cosmetic: the empty graph and the right edge carry one extra column gap; trim or document as margin | a layout width test | none |

Order: P1 and P2 together; then P4; then P5; P3, P8 and P6 wait on decisions; P7 follows its own briefs.
