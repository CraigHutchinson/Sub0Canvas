# Plan: views and extensions

Open work only. Each item names the test to see failing first.

| # | item | test first | depends on |
|---|---|---|---|
| P3 | Decide the pixel bound (S24): a depth or pixel cap in `view-spec-1`, or document nesting depth as the author's choice. A cap is a contract change, so it needs a version decision | a 100-deep chain is refused or clipped as decided | owner decision |
| P6 | Extension script with isolation and agentic self-extension (backlog item 21): design first. Not before the squad's first-party extension needs it | a design doc is accepted; no code | owner |
| P7 | Commands in views, link health, cross-document anchors: each extends this contract (a new schema version or renderer) and is its own block-level change | per the front-door brief | FD6, FD9, FD11 |
| P8 | Settle the contract's home with Fabric W7 (D1) | agreement recorded in DECISIONS section 9 | Fabric W7 |
| P11 | A view root: a view definition may name a root (project, folder or file) and per-region levels, and the pane takes its data from one root fold request. Spec first (a new section), then the Canvas-mode root in the viewer; the library's root is the receiving half | `test/view-shell.test.js`: a root request shows folder rows, a run and one file at declarations; the raw project toggle is gone (**done as a proof of concept**; left: a root named by a view definition) | the library root ([FOLDING.md](../../FOLDING.md) 11.2a) |
| P10 | State how long a `view-spec-1` manifest stays valid when a second version exists | a rule and a test of the refusal or acceptance | owner decision |

Order: P3, P8 and P6 wait on decisions; P7 follows its own briefs.
