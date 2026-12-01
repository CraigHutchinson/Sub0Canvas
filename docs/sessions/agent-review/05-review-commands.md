# Follow-up session: the review cost metrics

Backlog: item 7. Design: [AGENT_REVIEW.md](../../AGENT_REVIEW.md) sections 2 and 6. Package 05 of [the agent review work](README.md); it also holds what package 07
left. The handler and per-writer acknowledgement are built (`test_review_commands`, `test_inbox`).

## Goal
The cost of a review inbox, and the growth of a frontier with the number of writers, are numbers that a change cannot move unnoticed.

## Left
Read first: `lib/src/review_commands.cpp`, `lib/src/frontier.cpp`, `bench/bench_inbox.cpp`, the `inbox` rows of `perf/metrics.json`, and the frontier row of
[DECISIONS.md](../../DECISIONS.md) section 9.

* A deterministic cost metric for `inbox` through the handler.
* A metric for the bytes of a frontier, and so of each `sub.ack@2` and last inbox page, against the number of writers.

## Done means
Both are in `perf/metrics.json`, accepted through the metrics tooling with a reason; `ctest --preset quick` passes.

## Environment and constraints
[AGENTS.md](../../../AGENTS.md). The library stays pure.
