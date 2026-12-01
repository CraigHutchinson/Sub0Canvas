# Follow-up session: `FileLog` on the shared log contract

Backlog: items 7 and 20. Contract: Sub0Fabric [CONTRACTS.md](https://github.com/CraigHutchinson/Sub0Fabric/blob/main/docs/CONTRACTS.md) sections 3 and 6 (its plan's A2). Design: [AGENT_REVIEW.md](../../AGENT_REVIEW.md)
section 5. Package 03 of [the agent review work](README.md). Built already: the test-only Sub0Fabric dependency, the shared vectors and the contract suite on
`MemoryLog` and the git ref store (`test_fabric_contract`), and `app/event_log_codec`.

## Goal
The `canvas-events-1` lines are written by one piece of code, and `FileLog` can report a failed append.

## Left
Read first: `app/event_log_codec.hpp`, `app/file_log.hpp` and `app/file_log.cpp`, `lib/tests/test_file_log.cpp`, `lib/include/sub0canvas/event.hpp`.

* `FileLog` uses the codec (header line with unknown members kept, whole lines to events); the torn-tail rule stays in `FileLog`.
* An atomic batch, `appendBatch(events) -> std::expected<void, std::string>`, with L7 (a refusal writes nothing) and L10 (after a failed write, nothing more).
  `Log::append` returns nothing and cannot report either. `FileLog` declares its crash atomicity (L11). It is not made into a store: it is converted away from
  later (contract section 6).

## Done means
A test pins `FileLog`'s bytes and they are unchanged; `ctest --preset quick` passes; the contract's table of implementations (section 8) is updated in Sub0Fabric.

## Environment and constraints
[AGENTS.md](../../../AGENTS.md). Out of scope: git; changing the `Event` envelope (frozen, A22).
