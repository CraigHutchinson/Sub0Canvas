# Block: views and extensions

Lets a consumer add pages, dock panels and drawn views to the Canvas viewer **as data**, with no script, markup or style of its own. A consumer declares
which layer of a document to read and how to draw it; the viewer does all reading and rendering inside fixed bounds.

**Contracts:** `extension-1` (the manifest), `view-spec-1` (one view), renderers `list@1`, `table@1`, `graph@1`.
**Rules:** every rule in the [spec](spec.md) is built and tested except those marked planned (see the counts there). Contract home is provisional (design D1).

| file | what it holds |
|---|---|
| [spec.md](spec.md) | the promise, as numbered rules |
| [consumer.md](consumer.md) | authoring a manifest, hosting it, providing it, diagnosing it |
| [design.md](design.md) | parts, data flow, decisions, limits |
| [plan.md](plan.md) | open work |
| [provenance.md](provenance.md) | old sources covered, conflicts, removal ledger |

## Known issues

* **A drawn graph has no pixel bound:** a deeply nested one is very large ([spec](spec.md) S24; the author's choice, [DECISIONS](../../DECISIONS.md) 9).
* **The contract's home is provisional**, so its files may move ([design](design.md) D1; P8).
* **A manifest written for one viewer version** has no stated validity in a later one (P10).
* **A view has no root.** A view definition names a layer and how to draw it; the pane's code data is the files read so far. A folded canvas anchored at the
  project, a folder or a file (a root, [FOLDING.md](../../FOLDING.md) 11.2a) is neither: it is a view definition plus the data of one fold request. The viewer's
  Canvas-mode root (`rootView` in `src/view.js`, a proof of concept) draws a root request but takes no root from a view definition (P11).

**Owns (code):** `src/extensions.js` (validation, selectors, bounded row projection), `src/graph.js` (compound layout), the renderer registry and dock in `src/view.js`.
**Owns (data):** `fixtures/front-door/extension.json`, `fixtures/front-door/graph.json`.
**Tests:** `test/view-shell.test.js` (T1–T11) and `test/view-contract.test.js` (T12), keyed in the spec.
**Depends on:** the layer projection (`item.links`, `data`, `state`) from the layered-document block, and the provider seam of the viewer shell block, neither yet captured here.
