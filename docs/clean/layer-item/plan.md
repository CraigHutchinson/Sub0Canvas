# Plan: layer item

| # | item | test first | depends on |
|---|---|---|---|
| P1 | Decide one name for identity across projections (`id` or `key`). A change touches the interchange (`layered-doc-1`), `query-1`, `review-1` and consumers, so it is a versioned decision, not a refactor | a cross-projection test asserting the chosen name in every writer | owner decision |
| P2 | Consolidate the five item-member writers into one function with named profiles (flat, store, snapshot-state, command, session). Review each profile's members first | the existing projection tests pass unchanged, and one new test fails if any profile drifts from the shared members | P1 for the name |
| P5 | Move `StoredItem::touchedBy` out of the public item (a side table in `putLayer`) | the public header no longer names it; replay results unchanged | store block |
| P6 | Make the key convention (L5) enforceable or state it as a producer rule in the consumer contract with a check in the mock squad | the mock squad fails a producer that changes a key between turns | consumers block |
| P9 | Decide whether the store refuses a `detailFormat` other than `text`, `markdown` or empty (conflict C6), or L11 says the value is open | a rejected-item test, or the rule reworded | owner decision |
| P7 | A unit of each projection's member list in one table kept by a test, so docs and code cannot drift | the table is generated or checked against the writers | P2 |
| P10 | Decide whether a flat layer's `number` is checked for uniqueness and order, or stated as the producer's to keep | a layer with a repeated number is reported, or the rule is written | owner decision |

Order: P2 with P1, then the rest.
