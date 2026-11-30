# Follow-up session: per-writer acknowledgement

Backlog: items 7 and 12. Contract: Sub0Fabric [CONTRACTS.md](https://github.com/CraigHutchinson/Sub0Fabric/blob/main/docs/CONTRACTS.md) section 4, `frontier-1` (its plan's A5). Design: [AGENT_REVIEW.md](../../AGENT_REVIEW.md)
section 6; [BACKBONE.md](../../BACKBONE.md) section 3.4. Package 07 of [the agent review work](README.md). Needs package 03 (the shared vectors).

## Goal
An event from another writer that arrives late is still delivered. Without this, a comment made on a second device can fall below an acknowledged cursor and be lost.

## Left
Read first: `lib/include/sub0canvas/inbox.hpp` (the position rule at the top); `lib/src/inbox.cpp`; `lib/tests/test_inbox.cpp` (the late-event case that pins today's
gap); `bench/bench_inbox.cpp` and the `inbox` rows of `perf/metrics.json`; R-BB-4 and R-BB-5 in [REQUIREMENTS.md](../../REQUIREMENTS.md).

* `Frontier` in the core, in the `log` module with a header of its own (the core links no Fabric code), passing `conformance/frontier-1.json` byte for byte.
* `sub.ack@2` with payload `{sub, frontier}`; `Inbox::frontier` of all events the store held (C4); `acknowledge` takes a frontier and joins it (C2);
  `InboxReader` filters per writer. A `sub.ack@1` log still replays to the same cursors, its `upTo` a floor under every writer.
* A subscription "from now" starts at the store's frontier, not at its head, so an older event not yet received is still delivered.
* Check W2 where this code stamps: a store stamps above every event it holds, both stores of its writer included.
* Decide and record how the frontier grows with the number of writers, with a metric for it.

## Done means
The pinned late event is delivered, and only once; shuffled merge orders give equal inboxes; replay equals live; metric changes are accepted with a reason;
`ctest --preset quick` passes. BACKBONE section 3.4 and `inbox.hpp` no longer describe the gap, and the contract's table of implementations says so.

## Environment and constraints
[AGENTS.md](../../../AGENTS.md). Out of scope: changing the `Event` envelope or the merge order.
