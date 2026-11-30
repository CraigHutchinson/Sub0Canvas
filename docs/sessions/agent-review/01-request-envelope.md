# Follow-up session: the request envelope as a module

Backlog: items 7 and 20. Contract: Sub0Fabric [CONTRACTS.md](https://github.com/CraigHutchinson/Sub0Fabric/blob/main/docs/CONTRACTS.md) section 7 (E1 to E6; its
plan calls this package A1). Package 01 of [the agent review work](README.md).

## Goal
One module for the versioned request and response envelope, so that `review-1` uses it instead of copying `query-1`'s, and Sub0Fabric has one thing to lift.

## Left
Read first: `lib/src/query.cpp` (`parseRequest`, `Failure`, `errorResponse`, `begin`, `finish`, `pageSize`, `nextCursor`, `cursorNumber`); [QUERY.md](../../QUERY.md)
sections 1 and 3; `cmake/modules.cmake` and [MODULES.md](../../MODULES.md).

* A new module, `envelope`: the schema name, `op` and `id`, the unknown-member policy, structured errors with the reserved codes, the response's opening and
  closing, the limit and its clamp, and the byte budget. It knows no operation, no document and no store: a protocol hands it its schema name, how to read its own
  members and what `at` holds.
* `query` uses it. A new module and the new dependency are design changes: list them in `cmake/modules.cmake` and MODULES.md.

## Done means
No behaviour changes: `test_query` and the `query` metrics pass unchanged; the module has its own test and closure program; the area gate passes, timing included.
QUERY.md section 1 links the contract and keeps only what is `query-1`'s own.

## Environment and constraints
[AGENTS.md](../../../AGENTS.md). Out of scope: paging `events` by frontier (E7: backlog item 20); any new operation.
