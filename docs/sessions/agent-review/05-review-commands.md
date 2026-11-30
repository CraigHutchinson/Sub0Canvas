# Follow-up session: the `review-1` command handler

Backlog: item 7. Design: [AGENT_REVIEW.md](../../AGENT_REVIEW.md) sections 2 and 3. Package 05 of [the agent review work](README.md). Needs packages 01, 02 and 07.

## Goal
Every review command as a pure function from a JSON request to a JSON response over a `Store`, so the command line now and `serve` later run the same code (R-AUTH-5).

## Left
Read first: package 01's envelope module (use it; copy nothing from `query.cpp`); `store.hpp` (`setState`, `link`,
`linksTo`, `item`, `head`, `numberOf`); `inbox.hpp` (`InboxReader`; `Inbox::items` carry no state, so read it from `store.item(key)`; register the subscription
reducers); `doc_layers.hpp` (`layerSummary`); `content_id.hpp`; package 02's functions; R-AUTH-1 to R-AUTH-5 in [REQUIREMENTS.md](../../REQUIREMENTS.md).

* `lib/include/sub0canvas/review_commands.hpp` and `lib/src/review_commands.cpp`: the operations in the design's table, `inbox` and `acknowledge` carrying
  package 07's frontier. Bounds (default and maximum `limit`, body size,
  request size) are policy data, as in `query-1`.
* REQUIREMENTS: name `test_review_commands` on the R-AUTH rows it checks, and claim nothing it does not check.
* `perf/metrics.json`: a deterministic cost metric for `inbox` through the handler, accepted through the metrics tooling with a reason.

## Done means
`test_review_commands` (label smoke), with a fixed clock, shows: the whole round (subscribe, comment, inbox, reply, state `done` with a reason, acknowledge, inbox)
with byte-compared responses; equal text from two writers makes two keys; a second comment leaves the first open; a retry with the same `key` makes no event; a
replayed store answers identically; every error is structured. AGENT_REVIEW.md gains its "As built" paragraph.

## Environment and constraints
[AGENTS.md](../../../AGENTS.md). The library stays pure. Out of scope: all I/O, and building anchors from files.
