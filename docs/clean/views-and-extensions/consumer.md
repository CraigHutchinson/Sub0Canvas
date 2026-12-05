# Consumer guide: views and extensions

For someone adding pages and panels to a Canvas viewer. Rule numbers (S#) point into [spec.md](spec.md). Every example is a repository fixture.

## 1. Write a manifest

Start from [`fixtures/front-door/extension.json`](../../../fixtures/front-door/extension.json). It declares two views over a `review` layer, one page holding both, and one panel:

```json
{
  "schema": "extension-1", "id": "review-fixture",
  "views": [
    { "schema": "view-spec-1", "id": "findings", "label": "Review findings", "layer": "review", "renderer": "list@1", "lines": ["state"] },
    { "schema": "view-spec-1", "id": "findings-table", "label": "Finding details", "layer": "review", "renderer": "table@1",
      "columns": [ { "label": "Finding", "field": "title" }, { "label": "Kind", "field": "kind" }, { "label": "State", "field": "state" } ] }
  ],
  "pages":  [ { "id": "findings", "title": "Findings", "views": ["findings", "findings-table"] } ],
  "panels": [ { "id": "review", "title": "Review queue", "slot": "inspector", "view": "findings" } ]
}
```

Choose the renderer by what the reader needs:

| need | renderer | you set |
|---|---|---|
| a scannable list of items with a line or two of detail | `list@1` | `title`, `lines` |
| several attributes side by side | `table@1` | `columns` |
| structure: parts inside parts, and what depends on what | `graph@1` | `contain`, `edges`, optionally `badges`, `live` |

What you may read from an item: `id`, `number`, `kind`, `title`, `detail`, `source`, `state`, and anything under `data` as `data.<name>[.<name>...]` (S5). Values that are not text, numbers or booleans show as empty (S11).

## 2. Draw a dependency graph

[`fixtures/front-door/graph.json`](../../../fixtures/front-door/graph.json) is a work plan drawn both as a list and as a graph. The parts you add to a view:

```json
{ "renderer": "graph@1",
  "contain": { "link": "partOf" },
  "edges":   [ { "link": "after", "direction": "target-first" } ],
  "badges":  [ { "field": "data.issues", "tone": "warn", "when": "nonzero", "label": "Issues" } ],
  "live":    { "key": "data.feed" } }
```

(These are the plan fixture's link kinds and fields; use your layer's. The fixture file holds the manifest under `extension` and sample `items`.) Reading it:

* An item with a `partOf` link to another **shown** item sits inside it. Containment is drawn as a group.
* `target-first` places the item an `after` link points at **before** the item that states it ("Verify `after` Build" puts Build first); `source-first` does the reverse (S17).
* A badge shows a field as a small coloured tag. `nonzero` hides a zero or non-number; `present` hides an empty value (S18).
* `live.key` names a field holding the id of an active text feed. While that feed is running the node shows a Live mark. It never moves the node (S19, S23).
* The graph shows what it could not place, under the picture: links to items outside the window, links past the scan budget, items with several parents, loops, bad placements, cycles (S22). Read that line before trusting the picture.

Keep a view within what the reader can take in: at most 100 nodes and 400 link records are read (S9, S21). Deep nesting makes a very large picture, and nothing limits its pixel size (S24), so keep nesting shallow.

## 3. Choose budgets

Defaults are the maximum: 100 rows, 32,768 characters of item text per view, 400 link records. Set `budget` lower for a panel in a narrow dock:

```json
"budget": { "rows": 20, "chars": 4000 }
```

The view says how many items and fields it left out, so a reader is never shown a silent truncation (S13).

## 4. Host it locally

```js
S0CanvasViewer.mount(hostElement, { extensions: [manifest] });
```

Load `src/extensions.js` and `src/graph.js` before `src/view.js`. Without `graph.js`, a `graph@1` view is drawn as a list with a notice (S15, S16). Each host has its own registry (S29).
To try the fixture: `npm run serve`, then open `/?extension=fixture`. **Findings** is the page, **Review queue** the inspector panel. `/` opens the plain shell.

## 5. Serve it from a provider

Add `extensions: [manifest, ...]` to the provider's manifest. To change or remove contributions later, return `extensions` on the **last** page of a changes reply: an array replaces, an empty array removes, leaving it out keeps what the viewer has (S30).
A reply cut off part-way, or an invalid array, changes nothing and shows a connection error (S31). A pinned reader keeps what it was shown until it unpins (S32).

## 6. Diagnose

| you see | cause | fix |
|---|---|---|
| `Canvas extension: invalid …` thrown at mount, or a connection error from a provider | the manifest broke a rule | check S1–S10: unknown field, bad id, missing view, a selector like `data.run()` |
| `Renderer "x" unavailable. Showing a list.` | the renderer name is unknown, or `graph.js` was not loaded | fix the name or load the script |
| `Extension page unavailable` | the route names a page the registry does not have | the extension was removed or never loaded |
| a view is empty | the layer is absent from the current turn, or every selector reads a non-scalar | check the layer name and selectors |
| the graph has few nodes | the row budget cut the window, or items lack `links` | raise `budget.rows` (to 100 at most); read the notes line |
| `Field text shortened` or `Showing n of m items` | a budget was reached | raise it, or accept it |

## 7. Not available

Buttons, forms or commands (planned, FD6); link staleness (planned, FD9); links across documents (planned, FD11); script, markup, styles or callbacks of any kind. Do not wrap a manifest in a build step to carry them: the viewer refuses any field it does not know.
When the squad's own extension needs script during development, that is a separate, first-party path; third-party script waits for the isolation design ([plan.md](plan.md) P6).

## 8. Changing from the earlier shape

A view's display name moved from `title` to `label`. `title` is now a **selector** heading each list row (default `title`). Rename in every `view-spec-1` entry; page and panel ids are unchanged.
