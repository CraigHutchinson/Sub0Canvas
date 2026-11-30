# Follow-up session: one log contract and one event codec

Backlog: item 7. Design: [AGENT_REVIEW.md](../../AGENT_REVIEW.md) section 5; [DECISIONS.md](../../DECISIONS.md) section 2 (the store contract suite). Package 03 of
[the agent review work](README.md).

## Goal
The contract every log backend must pass, and the `canvas-events-1` lines written by one piece of code, before a second durable backend exists.

## Left
Read first: `lib/include/sub0canvas/event.hpp` (`EventSource`, `Log`, `MemoryLog`, `eventJson`, `parseEvent`); `app/file_log.hpp` and `app/file_log.cpp` (the header
parser is file-local; `fileLogHeaderLine` is already public); `lib/tests/test_file_log.cpp`.

* `app/event_log_codec.{hpp,cpp}`: header line write and parse (unknown members kept), and a batch of whole lines to events (a whole line that is not an event is an
  error). `FileLog` uses it; the torn-tail rule stays in `FileLog`.
* An atomic batch append, `appendBatch(events) -> std::expected<void, std::string>`. `Log::append` returns nothing, so it cannot report a failed write. Each backend's
  header states what "atomic" promises there.
* `lib/tests/log_contract.hpp`: append; `since(position)`, past the end included; `size`; unknown envelope members kept; batch order; a bad line refused; a reopened
  log equals the one in memory. Run it on `MemoryLog` and `FileLog`.

## Done means
Both backends pass the one suite; a test pins `FileLog`'s bytes and they are unchanged; `ctest --preset quick` passes.

## Environment and constraints
[AGENTS.md](../../../AGENTS.md). Out of scope: git; changing the `Event` envelope (frozen, A22).
