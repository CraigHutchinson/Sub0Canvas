# Plan: layer item

| # | item | test first | depends on |
|---|---|---|---|
| P1 | Decide one name for identity across projections (`id` or `key`). A change touches the interchange (`layered-doc-1`), `query-1`, `review-1` and consumers, so it is a versioned decision, not a refactor | a cross-projection test asserting the chosen name in every writer | owner decision |
| P2 | Consolidate the five item-member writers into one function with named profiles (flat, store, snapshot-state, command, session). Review each profile's members first | the existing projection tests pass unchanged, and one new test fails if any profile drifts from the shared members | P1 for the name |
| P3 | Run the C++ tests that carry L1, L3, L4, L7, L9, L11, L13 on a C++23 toolchain (GCC 14 or Clang with `<print>`) and mark them run | `ctest` shows them passing | a toolchain (needs approval to install) |
| P4 | C++ tests for the rules marked *built, no test*: L2 rejected items, L8 states, L10 hidden links, L12 column and range members, L14 layer meta, L15 store layer owning its name | each seen failing when its code is removed | P3 |
| P5 | Move `StoredItem::touchedBy` out of the public item (a side table in `putLayer`) | the public header no longer names it; replay results unchanged | store block |
| P6 | Make the key convention (L5) enforceable or state it as a producer rule in the consumer contract with a check in the mock squad | the mock squad fails a producer that changes a key between turns | consumers block |
| P8 | Settle whether `test_query.cpp:495` still passes now that links carry `health` (conflict C4); if it fails, it was failing on `main` | the C++ run in P3 | P3 |
| P7 | A unit of each projection's member list in one table kept by a test, so docs and code cannot drift | the table is generated or checked against the writers | P2 |

Order: P3 first (it turns reads into runs), then P4, P2 with P1, then the rest.
