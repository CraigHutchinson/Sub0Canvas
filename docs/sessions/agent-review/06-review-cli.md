# Follow-up session: a review round on this repository

Backlog: item 7. Design: [AGENT_REVIEW.md](../../AGENT_REVIEW.md) sections 3 and 7. Package 06 of [the agent review work](README.md). The command line is built
(`test_review_cli`, `test_agent_smoke`, [the agent smoke](../../TESTING.md#the-agent-smoke)).

## Goal
One real round on real work, and anchors that a `blocks` subscription matches.

## Left
Read first: `app/review_cli.cpp`; `app/history.cpp` (a `RevisionIndex` built through `GitSource`); `lib/include/sub0canvas/anchor.hpp`.

* `--anchor path:line` takes the block id from the revision index at `HEAD`; today it is empty. Measure what that costs a command.
* Steps 1-3 of the round in [AUTHORING.md](../../AUTHORING.md) section 1 on this repository with `--local`, its cost and findings recorded in working notes
  ([sessions/README.md](../README.md)).

## Done means
A comment made from the command line is delivered to a `blocks` subscription (`test_review_cli`), and the round's findings are backlog items or fixed.

## Environment and constraints
[AGENTS.md](../../../AGENTS.md). Out of scope: push, fetch, the viewer.
