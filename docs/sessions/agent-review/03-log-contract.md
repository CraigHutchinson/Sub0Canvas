# Follow-up session: the shared log contract and one event codec

Backlog: items 7 and 20. Contract: Sub0Fabric [CONTRACTS.md](https://github.com/CraigHutchinson/Sub0Fabric/blob/main/docs/CONTRACTS.md) sections 2 to 4 and 6 (its plan's A2). Design: [AGENT_REVIEW.md](../../AGENT_REVIEW.md)
section 5. Package 03 of [the agent review work](README.md). Needs one Sub0Platform tag pinned by both repositories (the plan's P1).

## Goal
Every log here passes Sub0Fabric's contract, the shared record vectors run in this repository's tests, and the `canvas-events-1` lines are written by one piece of
code, before a second durable backend exists. No contract of our own.

## Left
Read first: the contract; Sub0Fabric's `include/sub0fabric/testing/log_contract.hpp` and `conformance/`; `lib/include/sub0canvas/event.hpp` (`EventSource`, `Log`,
`MemoryLog`, `eventJson`, `parseEvent`); `app/file_log.hpp` and `app/file_log.cpp`; `lib/tests/test_file_log.cpp`.

* A **test-only** dependency on Sub0Fabric, pinned by commit until it has a tag. The library and an embedding consumer gain nothing (`consumer/mock_squad`
  proves it).
* A test that runs `conformance/canvas-event-1.json` through `parseEvent` and `eventJson`.
* `app/event_log_codec.{hpp,cpp}`: header line write and parse (unknown members kept), and a batch of whole lines to events (a whole line that is not an event is
  an error). `FileLog` uses it; the torn-tail rule stays in `FileLog`.
* An atomic batch, `appendBatch(events) -> std::expected<void, std::string>`, with L7 (a refusal writes nothing) and L10 (after a failed write, nothing more).
  `Log::append` returns nothing and cannot report either. Each backend declares its crash atomicity (L11).
* A test adapter that gives `MemoryLog` the shape `checkLogContract` asks for (per-writer positions and cursors over a log of positions), and run the suite on it.
  `FileLog` is not made into a store: it is converted away from later (contract section 6), so it takes the codec, L7 and L10 only.

## Done means
The vectors and the suite pass; a test pins `FileLog`'s bytes and they are unchanged; `ctest --preset quick` passes; the contract's table of implementations
(section 8) is updated in Sub0Fabric.

## Environment and constraints
[AGENTS.md](../../../AGENTS.md). Out of scope: git; changing the `Event` envelope (frozen, A22).
