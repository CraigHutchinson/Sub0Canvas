# Plan: the provider seam

Open work only. Each item names the test to see failing first.

| # | item | test to see failing first | needs |
|---|---|---|---|
| P1 | Take the source off the page when access to it is refused, not only its layers and feeds (S12) | `test/view-shell.test.js`: a 403 after a shown cut leaves no source text | **owner decision**: remove at once, or keep and mark it as no longer readable |
| P2 | Bound what the page keeps: repository texts and feed chunks | `test/provider.test.js`: a long feed holds at most the limit and marks the omission | a stated limit |
| P3 | Pin the untested rules: S1, S3, S4, S9 to S12, S14, S17, S20 to S25 | each rule's refusal in `test/provider.test.js`, seen to fail with the check removed | none |
