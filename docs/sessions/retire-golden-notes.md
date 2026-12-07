# Working notes: retire the captured golden fixtures, register C and C++ on tree-sitter

Deleted at close, after what survives has moved to RESUME, BACKLOG and the design docs.

## Done

* The three captured attempts are `.squad` scenarios `c1`, `c2`, `c3` with the recorded replies and calculator texts verbatim; the gate rules come from the
  ten failing tests, with each test's own failure message (gate syntax `fails with <message>`), so `parseIssues` localises them as it did on the recorded
  verdicts. The regenerated `canvas.json` logs match the recorded ones revision for revision (from, to, delta).
* The recorded reply 1 of the six-failure attempt has no `=== END EDIT ===`. Today's reply framing refuses it; the scenario keeps it verbatim, expects the
  refusal and adds the resend with the line closed. The refused reply takes turn 2, so the next layer file is `turn-3`.
* The gate's compile rule reports every place with an optional note (`with note <note>`); `g8-diagnostic-at-three-places` covers one message at three places.
* `test_attempt_replay` replays all 26 mock attempts (claims and views included: they agree too), rebuilding a diagnostic's further places from its anchors.

## Defects and smells met

* The top-level `test_consumer_mock_squad` passes `CPM_Sub0Platform_SOURCE=${Sub0Platform_SOURCE_DIR}`, which is the `cpp` subdirectory; configured by hand
  in a fresh directory, that gives no `Sub0Platform::sub0platform` target (the root of the checkout works). Not checked whether the ctest path hits it.
* `docs/MOCK_SQUAD.md` said the parser accepts an EDIT that is never closed at the end of a reply; it is refused now.
