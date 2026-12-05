# Design: views and extensions

## Parts

| part | does | does not |
|---|---|---|
| `src/extensions.js` | validates manifests, compiles view specs into selectors and budgets, resolves page/panel/view references, projects bounded rows | touch the DOM, fetch, or know a renderer's output |
| `src/graph.js` | places a bounded window of items from keys and links alone (containment, ranks, order) and counts what it could not place | read text, badges or state; draw |
| renderer registry and dock in `src/view.js` | maps `renderer` names to draw functions, owns route state, page and panel placement, live marks, the provider cut handling | validate manifests |
| provider seam | carries `manifest.extensions` and `changes` replies | interpret a manifest |

Flow: manifest (host or provider) → `compile` (pure, whole-or-nothing) → registry in the viewer → on each render, the layer for the current turn → `projectViewRows` → renderer → DOM.
The compile step either yields a complete registry or throws; the viewer swaps registries atomically and keeps the old one on error (S31).

## Decisions

**D1. The contracts live here, offered to Fabric as its W7 content; no consumer copy.** Why: the shell is the first implementation and is provable on a fixture. Against: shared contracts belong to Fabric, so a later move is possible.
The alternative, Fabric first, gives one home from the start but a contract with no implementation. Status: provisional, open until agreed against Fabric W7 and the panel contract. (Source: DECISIONS section 9.)

**D2. Data only, no script.** A declaration cannot carry code: unknown fields are refused rather than ignored, so the data stays safe to accept from a provider. Executable extensions need isolation first (what each may read and call, no reach to the command token), which is a separate design (plan P6).

**D3. One bounded projection shared by every renderer.** The rule "read at most the window, at most N characters" is written once. A renderer cannot exceed it, and a source with a huge layer costs the same as a small one (the tests read through a proxy to prove untouched items are never visited).

**D4. Geometry from structure alone.** A node's position depends on keys and links, never on text, state or live marks, so a status change or a feed starting does not move anything under the reader's eye (S19).

**D5. Report, don't repair, and don't fail.** Bad structure in a graph (loops, several parents, links to ancestors) is flattened to something drawable and counted visibly. The reader is told that the picture is partial instead of the view disappearing.

**D6. Fallback to list.** An unavailable renderer degrades to the list view with a notice, so a manifest written for a newer viewer still shows its content.

## Layout algorithm (for maintainers)

1. Take the first `rows` items; map ids to positions (a duplicated id maps to no one, and each copy stands alone).
2. Read each item's links up to the shared edge budget. A containment link to a shown item is a parent choice; an edge link becomes a dependency; anything else to an unshown item is counted *outside*.
3. A node with exactly one parent choice keeps it; otherwise it is placed at top level and counted invalid. Containment loops are cut and counted.
4. Lift each dependency to the nearest pair of sibling ancestors; one that is between an item and its own ancestor or descendant is counted invalid.
5. Per sibling group: strongly connected components share a rank (counted as cycles); longest path assigns columns; columns are ordered by mean neighbour position in a forward and a backward sweep, ties by source order.
6. Sizes are computed bottom-up (group = member extents plus padding plus header); positions top-down, columns centred vertically.

Constants (node width, gaps, padding) are implementation values, not part of the contract.

## Known limits

* Pixel size is unbounded (S24). Nesting is recursive in depth up to the row budget; 100 levels work.
* `layoutGraph` assumes well-formed link records (S25); the viewer's own model supplies them.
* The layout is a heuristic: crossings are reduced, not minimised.
* Contract home is provisional (D1); a move changes the file locations, not the data forms.
* No requirement identifiers exist for this block in REQUIREMENTS.md; the spec rules here are the first stable numbering.
