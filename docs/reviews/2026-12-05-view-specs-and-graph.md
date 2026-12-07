# Review: view specifications and compound graphs (2026-12-05)

**Scope.** `85a552d` (bounded views from `view-spec-1`), `1dd9339` (decision link), `f1f0e11` (`graph@1`, `src/graph.js`, `renderGraph` in `src/view.js`). Snapshot: `origin/main` `f1f0e11`.

**How far this goes.** Read `src/graph.js` and `src/extensions.js` in full and `renderGraph` in `src/view.js`; ran `test/view-shell.test.js` (26 pass, 1 skipped) and the whole `npm test`; probed `layoutGraph` directly with malformed and boundary input. The native build was not made, so 55 tests skipped. The CSS and the browser rendering were not looked at.

## Verdict

Sound. Containment cycles, duplicate keys, self-containment, edges to ancestors, dependency cycles and the scan budget are all handled and counted rather than thrown. Nothing blocks. The items below are follow-ups.

## Findings

| # | Severity | Finding | Follow-up |
|---|---|---|---|
| 1 | low | `layoutGraph` throws on a null element in `item.links` (`Cannot destructure property 'kind' of 'links[i]'`). Not reachable through the viewer today: `src/model.js:118` filters links to well-formed ones. It becomes reachable if `layoutGraph` is fed items from another path (the extension registry hands layers straight to renderers). | Guard in `graph.js` (`if (!link) continue`) or state the precondition at the top of `layoutGraph`, with a test that feeds it malformed links directly. |
| 2 | low | Graph tests exercise cycles and budgets through the viewer only. There is no unit test of `layoutGraph` alone for duplicate ids, self-containment, a 100-deep containment chain (3468 x 6200 px, which works but is large), or an empty window. The probe passed on all of them. | Add `test/graph.test.js` from the probe cases so the guarantees are pinned at the layout level. |
| 3 | low | A 100-deep containment chain yields a 3468 x 6200 px canvas. The row budget bounds node count but not pixel size. The scroll region copes; the cost is a very large DOM box. | Decide whether a depth or pixel cap belongs in the view budget (`view-spec-1` has `rows`, `chars`, `edges` only), or document that nesting depth is the author's choice. |
| 4 | low | `Math.max(0, layout.width) + 2 * graphPadding + columnGap` leaves an empty graph 76 px wide, one `columnGap` more than the padding needs; the same extra gap sits on the right of every non-empty graph. Cosmetic. | Subtract the trailing gap, or leave it and note it as intended margin. |
| 5 | info | `npm test` fails `history.test.js` "the captured plumbing output is what the generator makes (byte-identical)": `log-path-docs.z differs`. A captured zlib file differs from what this host's git generates. The commits under review touch none of it. Probably host-dependent (git or zlib version), not a regression; not confirmed. | Reproduce on the owner's machine; if it is the compressor, compare decompressed content instead of the compressed bytes. |
| 6 | info | 55 tests skip here because `sub0canvas` is not built, so the native providers behind these views were not exercised by this review. | Run the full tier where the native build exists before the next release. |

## Status

Findings 1 and 2 are closed: `layoutGraph` skips malformed link entries, and `test/view-contract.test.js` pins the layout guarantees. Finding 4 is closed by a layout width test. Finding 3 remains open as plan item P3 of [the clean-room block](../clean/views-and-extensions/plan.md); 5 and 6 are environmental.

## Not reviewed

Rendering and CSS of the graph in a browser, the accessibility of the SVG paths beyond the labels in the code, and the docs edits (`EXTENSIONS.md`, `MODULES.md`) beyond checking they agree with the code.
