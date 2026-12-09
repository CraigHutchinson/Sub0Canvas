# Consumer guide: layer item

Rule numbers (L#) point into [spec.md](spec.md).

## 1. Produce items

**Flat (a producer that just reports):** fill `LayerItem`: `key` (stable, L5: yours to keep, the library cannot tell a changed key from a new item; a scenario of the mock squad checks it), `kind`, `title` (one line), `detail`, `anchors` (L12, L13), and the layer it belongs to. Give a block id when the place lies in a block, otherwise a path and line.
Set `confidence` to `exact` when you named the line and `suspect` when you inferred it (a failing test's subject).

**Into the store (an item that has a life):** hand `ItemInput` to `putLayer`: the `LayerItem` plus `data` (a JSON object; empty for none) and `detailFormat` (`text` or `markdown`). Do not set `number`: the store derives it (L3). An empty key or a `data` that is not an object is refused and counted (L2).
Change the state, tags and links afterwards through the store's own calls, not by re-putting.

## 2. What a reader receives

One item of the demo document (a flat layer, `fixtures/demo/attempt-1/layers/turn-2.json`):

```json
{"number": 1, "id": "issue-cstdlib", "kind": "warning", "title": "'<cstdlib>' is included but only atoi uses it",
 "detail": "src/parser.cpp:2:1: warning: include could be narrowed [misc-include-cleaner]",
 "anchors": [{"blockId": "", "path": "src/parser.cpp", "line": 2, "confidence": "exact"}]}
```

A store item adds `source`, `state`, `tags` and, when present, `links`, `detailFormat`, `data` (L7). Read members by name, never by position, and treat absent optional members as empty.

## 3. Show items in the viewer

The viewer needs only `id` and `anchors`; everything else is optional and defaulted (L16, L17). Link targets are resolved by exact `id` in the current turn; an unknown or ambiguous target is shown as text.
To draw a layer in your own way, declare a view over it ([views and extensions](../views-and-extensions/consumer.md)): selectors read `id`, `number`, `kind`, `title`, `detail`, `source`, `state` and `data.*`.

## 4. Choose what goes in `data`, tags and links

| you want | use | why |
|---|---|---|
| a number, a duration, a coverage figure the view shows | `data.<name>` | open, kind-specific, readable by view selectors |
| to group or filter items | a tag | the query layer filters by tag; a `private/<actor>` tag hides an item from other readers |
| to say how one item relates to another | a link of an existing kind (L9) | the store keeps a reverse index, so "what implements this?" is a lookup |
| to say which code it concerns | an anchor | only anchors follow a block through renames and merges |

## 5. Diagnose

| you see | cause | fix |
|---|---|---|
| items missing from a viewer layer | the item has no `id`, or no `anchors` array: it is reported and the item dropped (L16, L18) | give every item a non-empty string id and an array |
| the same item has `key` in one output and `id` in another | two projections (L1) | read the name the output documents; this is a known inconsistency |
| a link does not show | its target is hidden, absent from the store, or not in the current turn (L10) | check the tag policy and the layer the target lives in |
| a number changed between turns | numbers are places, not identities (L3, L5) | track an item by key |
| `rejected` is non-zero after `putLayer` | an empty key, or `data` that is not an object (L2) | fix the producer |
