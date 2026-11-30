# Follow-up session: the library seams the review commands need

Backlog: item 7. Design: [AGENT_REVIEW.md](../../AGENT_REVIEW.md) sections 2 and 3. Package 02 of [the agent review work](README.md).

## Goal
Three additive public functions, so the command handler copies no library code and cannot close another comment by accident.

## Left
Read first: `lib/include/sub0canvas/store.hpp`, and in `lib/src/store.cpp` `putLayer`, `emit` and the file-local `putPayload` and `sameContent` (`putLayer` marks every
open or held item of the same layer and source that is not offered `done`); `lib/include/sub0canvas/inbox.hpp` and the file-local query reader in `lib/src/inbox.cpp`;
`lib/include/sub0canvas/anchor.hpp` and the file-local `SourceAnchor` JSON writer and reader in `lib/src/view.cpp`; `lib/src/json_util.hpp`; `docs/INTEGRATION.md`;
`lib/tests/test_store.cpp`, `test_inbox.cpp`, `test_views_sessions.cpp`.

* `Store::putItem(layer, source, const ItemInput&)` answering `created`, `updated`, `unchanged` or an error (an empty key, `data` that is not a JSON object). It makes
  at most one `item.put@1`, never scans for vanished items and never changes a state.
* `parseSubscriptionQuery(json)` and `subscriptionQueryJson(query)` in `inbox.hpp`, moved out of `inbox.cpp`, not copied.
* `sourceAnchorJson(anchor)` and `parseSourceAnchor(json)` in `anchor.hpp`, moved out of `view.cpp`, not copied.
* List the three as additive changes in `docs/INTEGRATION.md`.

## Done means
New cases show that two `putItem` calls with one source leave both items open, each outcome, a replayed store equal to the live one, and both JSON forms
round-tripping. View and golden bytes and the deterministic metrics are unchanged; `ctest --preset quick` passes.

## Environment and constraints
[AGENTS.md](../../../AGENTS.md). The library stays pure. Out of scope: changing `putLayer`; the command handler.
