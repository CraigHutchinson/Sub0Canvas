# Canvas viewer extensions

The browser shell accepts an array of `extension-1` manifests. This is the provisional contract in Canvas for Fabric W7 to adopt. The shell implements the
manifest in [src/extensions.js](../src/extensions.js) and supplies all DOM, navigation and rendering. An extension contains JSON data and can name layers
of the current document and turn. Titles and item names are rendered as text.

## Manifest

Use [the fixture](../fixtures/front-door/extension.json) as a complete sample. The manifest has `schema: "extension-1"`, an `id` and three arrays.

| Array | Entry fields | Behavior |
| --- | --- | --- |
| `views` | `id`, `title`, `layer`, `renderer` | `list@1` renders the first 100 item titles, in layer order. The view reports an empty layer or omitted rows. An unavailable renderer visibly falls back to this list. |
| `pages` | `id`, `title`, `views` | The sidebar links to the page by title. The center renders its named views in order. The route uses the qualified `page=<extension>/<id>` alongside the document and turn. A route whose page is unavailable says so. |
| `panels` | `id`, `title`, `slot`, `view` | The shell places the named view in the `nav` or `inspector` dock alongside the shell's controls. |

Identifiers are lowercase ASCII with digits and hyphens allowed after the initial letter, up to 64 characters. IDs are unique within their manifest and
contribution kind. Extension IDs are unique across the supplied array. A page holds at least one view and cannot name a view twice. All references
resolve inside the declaring extension. Labels, layer names and renderer names must contain some non-whitespace text and are capped at 160 JavaScript
string code units. The registry rejects undeclared fields and invalid references. Script, markup, styles, callbacks and network requests are outside the
declaration.

## Hosts and providers

Load `src/extensions.js` before `src/view.js`. A local host can supply `S0CanvasViewer.mount(host, { extensions })` and load regular Canvas entries.
A provider advertises its own array through `manifest.extensions`. It can replace or clear the array on the final page of `changes`. Omission on a
normal change cut retains the current array, and an empty array removes the contributions. On recovery from an expired frontier the fresh manifest
is authoritative. An invalid provider declaration reports a connection error and retains the prior registry. An in-session pin holds its displayed
contributions until unpin. Opening local entries detaches the provider and returns to the host's registry.

Run `npm run serve` and open `/?extension=fixture` on the viewer origin. In **Findings**, the page and **Review queue** panel draw from the demo's
review layer at the selected turn. Use `/` and **Demo** to open the same document in the plain shell. Folder opening through `file://` still works.
The fixture is also exercised through the host API and a fixture provider in [test/view-shell.test.js](../test/view-shell.test.js).

The [front-door plan](sessions/canvas-front-door.md) tracks the independent `view-spec-1` contract, shared renderer registry, additional read sources and
renderers, and offline replay. The current manifest only composes lists from layers available in the open document.
