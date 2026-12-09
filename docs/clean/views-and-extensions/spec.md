# Specification: views and extensions

Marks: `[built: T]` is built and shown by test T (a test in `test/view-shell.test.js`, keyed below); `[built, no test]` is built (the code enforces it) but no test seen fails without it; `[planned]` is not built.
The test attributions were checked against the assertions, not the titles.

Test key: **T1** a data extension contributes a scoped page and panel only to its own host · **T2** an extension from a provider manifest appears with the document and leaves on local open · **T3** incomplete provider pages never change the registry and a complete cut can revoke it · **T4** extension declarations reject executable fields and identify a renderer fallback · **T5** view projection visits only its bounded window and reads own scalar fields · **T6** versioned specifications render one declared layer as a list and an accessible table within their budgets · **T7** a compound graph orders linked parts and keeps node positions when their status changes · **T8** compound layout handles dependency and parent cycles and limits link work · **T9** graph projection inspects at most 100 nodes and 400 links · **T10** an authorized live feed marks only its graph node and a session pin hides live telemetry · **T11** the viewer shell has no consumer-specific name · **T12** `test/view-contract.test.js`, one test per rule group, titled with the rule numbers it pins.

## 1. Vocabulary

* **Layer**: a named list of items in the current turn of a document. An absent layer is an empty list.
* **Item**: has `id`, and optionally `number`, `kind`, `title`, `detail`, `source`, `state`, `data` (a record) and `links` (each `{kind, key}`).
* **Selector**: a field path (S5) that reads one scalar from an item.
* **Registry**: the compiled set of pages and panels currently contributed to a viewer.

## 2. Manifest (`extension-1`)

* **S1** A manifest is a record with exactly `schema: "extension-1"`, `id`, `views`, `pages`, `panels`; the last three are arrays. Other fields are refused. [built: T4]
* **S2** An identifier matches `^[a-z][a-z0-9-]{0,63}$`. A label, layer name or renderer name has non-whitespace text and at most 160 UTF-16 code units. [built: T12]
* **S3** Extension ids are unique across the supplied array; view ids, page ids and panel ids are each unique within their manifest. A violation refuses the whole array. [built: T4, T12]
* **S4** A page is exactly `{id, title, views}`. `views` is non-empty, has no repeats and names only views of the same manifest. A panel is exactly `{id, title, slot, view}`
  with `slot` of `nav` or `inspector` and `view` naming a view of the same manifest. [built: T4, T12]
* **S4a** Nothing executable is accepted: no script, markup, style, callback or network reference, since no field can carry one and unknown fields are refused. [built: T4, T5]

## 3. View specification (`view-spec-1`)

* **S5** A selector is one of `id`, `number`, `kind`, `title`, `detail`, `source`, `state`, or `data.<a>[.<b>...]` with one to four further components, each matching `^[A-Za-z_][A-Za-z_0-9-]*$`;
  at most 160 code units in all. Anything else refuses the view. [built: T5, T12]
* **S6** A view has required `schema: "view-spec-1"`, `id`, `label`, `layer`, `renderer`, and optional `title`, `lines`, `columns`, `budget`, `contain`, `edges`, `badges`, `live`. Other fields are refused. [built: T4, T5]
* **S7** `title` is the selector heading each list row (default `title`). `lines` are further selectors for list rows. `columns` is 1 to 12 `{label, field}` entries; without it the table has one column, **Item**, using `title`. [built: T6, T12]
* **S8** `title` plus `lines` plus graph `badges` total at most 12 selectors. `lines` has at most 11 entries. [built: T12]
* **S9** `budget` is `{rows, chars, edges}`, each optional, integers: `rows` 1 to 100 (default 100), `chars` 1 to 32,768 (default 32,768), `edges` 0 to 400 (default 400). Out of range refuses the view. [built: T5, T9, T12]
* **S10** Graph fields (`contain`, `edges`, `badges`, `live`) are validated on every view and have effect only under `graph@1`. [built: T12]

## 4. Reading

* **S11** A selector reads only **own** properties and yields a value only if it is a string, number or boolean; anything else, or an absent path, reads as empty text. [built: T5]
* **S12** Rows are the first `budget.rows` items of the layer, in layer order. Items beyond are counted as omitted, not inspected. [built: T5, T6]
* **S13** Each cell holds at most 512 code units. Text over the limit is cut and ends with `…`; a cut never splits a surrogate pair. Cells draw down the shared `budget.chars`; when it is spent no further
  row is visited. The view reports the number of omitted rows and of shortened cells. [built: T5, T6]
* **S14** `list@1`, `table@1` and `graph@1` share this one projection. A table is accessible as a table (headed columns). [built: T6]

## 5. Renderers and fallback

* **S15** `list@1` and `table@1` are always registered. `graph@1` is registered only where the graph layout is loaded. [built: T4 for list; `view-shell` S15 for graph registration only where loaded]
* **S16** A view whose renderer is not registered is drawn as a list and says: `Renderer "<name>" unavailable. Showing a list.` [built: T4]

## 6. Graph (`graph@1`)

* **S17** `contain` is `{link}`: an item's link of that kind names its parent among the shown rows. `edges` is up to 12 `{link, direction}`, `direction` of `source-first` (the stating item is placed before the target) or
  `target-first`; a link kind appears once and is not also the `contain` kind. [built: T7, T12]
* **S18** `badges` are `{field, tone, when, label?}`, `tone` of `neutral`, `warn`, `ok`; `when` of `present` (non-empty scalar) or `nonzero` (finite, non-zero number). `live` is `{key, label?}`; its label defaults to `Live`. [built: T7, T10 for a nonzero badge and live; T12 for tones and declaration checks; `view-shell` S18 for rendering of `present`]
* **S19** Geometry depends only on item keys and links. Text, badges, status and live marks never move a node. [built: T7]
* **S20** A group is sized from its members. A dependency between descendants orders their nearest sibling ancestors. A dependency cycle is placed in one column. [built: T7, T8]
* **S21** At most `budget.rows` nodes and `budget.edges` link records (counted across the shown nodes in order) are examined. Links beyond that are counted as *outside the scan budget*. [built: T9]
* **S22** Apart from S25, the graph does not fail on malformed structure. It counts and reports: links to items not shown (*outside this view*); a node with several parents, a containment loop (flattened to top level), a self-containment, a dependency to an
  ancestor or descendant (*invalid placement*); dependency cycles (*cycles*). A duplicated item id places each copy as a top-level node. [built: T8, T12]
* **S23** A live mark appears on a node only while its `live.key` value names an authorized active feed, and disappears when the feed ends, fails or is withdrawn. It is absent under a session pin and in offline replay. [built: T10]
* **S24** Node count is bounded by S9; **pixel size is not bounded** (a 100-deep nest is about 3,500 by 6,200 px, which T12 records so that a cap changes this rule and its test together). [planned: decision open, plan P3]
* **S25** Layout skips a `links` entry that is not a record with string `kind` and `key`; a skipped entry still counts toward the scan budget (S21). [built: T12]

## 7. Pages, panels and routing

* **S26** A page is addressed `<extension-id>/<page-id>`. The route carries `page=<that key>` beside the document and turn. A route naming an unavailable page shows the heading *Extension page unavailable*. [built: T1 for the route; `view-shell` S26 for the unavailable-page heading]
* **S27** A page draws its views in the order named. A panel draws its view in the `nav` or `inspector` dock beside the shell's own controls. [built: T1]
* **S28** The shell code names no consumer. [built: T11]

## 8. Hosting and providers

* **S29** A local host passes `extensions` (an array of manifests) to `S0CanvasViewer.mount(host, {extensions})`. Registries are per host and never shared between hosts. [built: T1]
* **S30** A provider advertises manifests as `manifest.extensions`, and may replace or clear them on the **final** page of `changes`. On a normal change cut, omission keeps the current registry and an empty array removes all
  contributions. After recovery from an expired frontier the fresh manifest is authoritative. [built: T2, T3]
* **S31** An incomplete page of a cut never changes the registry. An invalid declaration from a provider reports a connection error and keeps the prior registry. [built: T3]
* **S33** For a repository with a folding source the pane may be rooted at a folder or the project: it draws one root fold request as folder rows, file rows with the file's own line numbers and declaration rows, with a level per folder or file, a row opened and folded back in place, and the same request's text as the raw view. Files not read are named, never read for the view unless it opens them. [built: proof of concept, `test/view-shell.test.js`]
* **S32** An in-session pin keeps its displayed contributions until unpin. Opening local entries detaches the provider and restores the host's own registry. [built: T2 for local open; `view-shell` S32 for the pin holding its contributions]

## 9. Not provided

Commands and forms, link health, cross-document anchors, presence, extension script of any kind, and renderers beyond the three above. [planned or out of scope; see [plan.md](plan.md)]

## Requirements

Which rules meet each need of [REQUIREMENTS.md](../../REQUIREMENTS.md); `open` names what is not met. Checked by `tools/trace/`.

| requirement | rules | open |
|---|---|---|
| R-EXT-1 | S1, S4a, S28, S29 |  |
| R-EXT-2 | S1, S3, S31 |  |
| R-EXT-3 | S9, S12, S13, S21 |  |
| R-EXT-4 | S16 |  |
| R-EXT-5 | S19 |  |
| R-EXT-6 | S30 to S32 |  |
| R-EXT-7 | S22, S25 | plan P3: no pixel bound |
