# Follow-up session: per-writer inbox cursors

Backlog: items 7 and 12. Design: [AGENT_REVIEW.md](../../AGENT_REVIEW.md) section 6; [BACKBONE.md](../../BACKBONE.md) section 3.4. Package 07 of
[the agent review work](README.md). Needs package 05.

## Goal
An event from another writer that arrives late is still delivered. Without this, a comment made on a second device can fall below an acknowledged cursor and be lost.

## Left
Read first: `lib/include/sub0canvas/inbox.hpp` (the position rule at the top); `lib/src/inbox.cpp`; `lib/tests/test_inbox.cpp` (the late-event case that pins today's
gap); `bench/bench_inbox.cpp` and the `inbox` rows of `perf/metrics.json`; R-BB-4 and R-BB-5 in [REQUIREMENTS.md](../../REQUIREMENTS.md).

* `sub.ack@2` with a frontier; `Inbox::frontier`; `acknowledge` takes it; `InboxReader` filters per writer. A `sub.ack@1` log still replays to the same cursors.
* The handler's `inbox` and `acknowledge` carry the frontier.
* Decide and record how the frontier grows with the number of writers, with a metric for it.

## Done means
The pinned late event is delivered, and only once; shuffled merge orders give equal inboxes; replay equals live; metric changes are accepted with a reason;
`ctest --preset quick` passes. BACKBONE section 3.4 and `inbox.hpp` no longer describe the gap.

## Environment and constraints
[AGENTS.md](../../../AGENTS.md). Out of scope: changing the `Event` envelope or the merge order.
