# Canvas viewer extensions

Canvas is the provisional home of `extension-1` and `view-spec-1` for Fabric W7, as recorded in [DECISIONS.md](DECISIONS.md#9-still-open).
[src/extensions.js](../src/extensions.js) validates the data and resolves manifest references. The shell owns navigation and DOM rendering.

## Manifest

Use [the fixture](../fixtures/front-door/extension.json) as a complete sample. The manifest has `schema: "extension-1"`, an `id` and three arrays.

| Array | Entry fields | Behavior |
| --- | --- | --- |
| `views` | [`view-spec-1`](#view-specification) objects | Views read a declared layer at the current turn using a registered renderer. |
| `pages` | `id`, `title`, `views` | The sidebar links to the page by title. The center renders its named views in order. The route uses the qualified `page=<extension>/<id>` alongside the document and turn. A route whose page is unavailable says so. |
| `panels` | `id`, `title`, `slot`, `view` | The shell places the named view in the `nav` or `inspector` dock alongside the shell's controls. |

Identifiers are lowercase ASCII with digits and hyphens allowed after the initial letter, up to 64 characters. IDs are unique within their manifest and
contribution kind. Extension IDs are unique across the supplied array. A page holds at least one view and cannot name a view twice. All references
resolve inside the declaring extension. Labels, layer names and renderer names must contain some non-whitespace text and are capped at 160 JavaScript
string code units. The registry rejects undeclared fields and invalid references. Script, markup, styles, callbacks and network requests are outside the
declaration.

## View specification

| Field | Meaning |
| --- | --- |
| `schema`, `id`, `label` | Required. Use `view-spec-1`, a manifest-local identifier and a display heading. |
| `layer`, `renderer` | Required. Read this layer at the current turn. Registered renderers are `list@1`, `table@1` and `graph@1`. An unavailable renderer falls back to the list and explains why. |
| `title`, `lines` | Optional field selectors for each list row. Defaults are `title` and no extra lines. |
| `columns` | Optional ordered table columns, each with a `label` and a `field` selector. The default table has one Item column using the title selector. |
| `budget` | Optional `rows`, `chars` and `edges`. Defaults and maxima are 100 rows, 32,768 UTF-16 code units of item text per view and 400 link records (`edges`, graphs only; 0 to 400). Each cell uses at most 512 code units. |

A field names an item's `id`, `number`, `kind`, `title`, `detail`, `source`, `state`, or a nested own property under `data`. The path
contains up to five components. The projection reads strings, numbers and booleans and renders them as text. The renderers share the same
row projection and preserve layer order. The reader inspects at most the row budget and up to 12 fields per row. It stops visiting rows when
it uses its text budget and reports shortened fields and omitted rows. Column headings and other UI labels have their own manifest limits.

## Graphs

Graph fields (`contain`, `edges`, `badges`, `live`) are checked on every view and take effect only under `graph@1`.

The [plan fixture](../fixtures/front-door/graph.json) draws a single layer as a list and a compound graph.

| Field | Graph behavior |
| --- | --- |
| `contain` | An optional `{link}` declaration. A matching link names the item's parent in the selected layer window. |
| `edges` | Optional `{link,direction}` entries. `source-first` orders the stating item before the target. `target-first` orders the target before the stating item. |
| `badges` | Optional `{field,tone,when,label?}` entries. Tones are `neutral`, `warn` and `ok`. `present` displays nonempty scalars. `nonzero` displays finite numbers other than zero. The title, lines and badges together have a 12-field limit, and `lines` has at most 11 entries. |
| `live` | Optional `{key,label?}`. The key is an item field that identifies an authorized active text feed. The mark defaults to Live and disappears when the feed ends, fails or is withdrawn. Pins and offline replay suppress live marks. |
| `budget.edges` | Maximum link records inspected among the graph's visible nodes, from 0 through 400. Defaults to 400. |

The node window uses the row budget. Text truncation, badges and live marks leave geometry alone. Containment groups are sized from their contents.
A dependency between descendants orders their nearest sibling groups. Dependency cycles share a column. Conflicting parents and containment loops
are flattened and reported. The graph also reports links outside the visible window, links beyond its scan budget and relationships that cannot be
placed. A view spec expresses neither ownership across documents nor link health.

## Hosts and providers

Load `src/extensions.js` and `src/graph.js` before `src/view.js` to enable all renderers. A local host can supply `S0CanvasViewer.mount(host, { extensions })` and load regular Canvas entries.
A provider advertises its own array through `manifest.extensions`. It can replace or clear the array on the final page of `changes`. Omission on a
normal change cut retains the current array, and an empty array removes the contributions. On recovery from an expired frontier the fresh manifest
is authoritative. An invalid provider declaration reports a connection error and retains the prior registry. An in-session pin holds its displayed
contributions until unpin. Opening local entries detaches the provider and returns to the host's registry.

Run `npm run serve` and open `/?extension=fixture` on the viewer origin. In **Findings**, a list and table draw from the demo's review layer
at the selected turn. **Review queue** reuses the list in the inspector. Use `/` and **Demo** to open the same document in the plain shell.
Folder opening through `file://` still works. The fixture is exercised through the host API and a fixture provider in [test/view-shell.test.js](../test/view-shell.test.js).

The [front-door plan](sessions/canvas-front-door.md) tracks additional read sources and renderer commands.
