# Provenance: views and extensions

## 1. Sources covered

| source | used for | covered |
|---|---|---|
| `src/extensions.js`, `src/graph.js`, `renderGraph` and the registry in `src/view.js` | every rule in the spec (read in full; the registry and provider cut code read at the points of use) | yes |
| `test/view-shell.test.js` (T1–T11), `test/view-contract.test.js` (T12) | the marks in the spec | yes |
| `fixtures/front-door/extension.json`, `graph.json`, `fixtures/README.md` rows | the consumer examples | yes |
| `docs/EXTENSIONS.md` | the contract text, compared rule by rule with the code | yes |
| `docs/MODULES.md` lines on `extensions.js`, `view.js`, `graph.js` | part responsibilities | yes |
| `docs/INTEGRATION.md` "Unreleased / since v0.5.0" (entry "Viewer declarations") | the `title` to `label` change | yes (consumer.md section 8) |
| `docs/DECISIONS.md` section 9 (W7 home row) | design D1 | yes |
| `docs/sessions/canvas-front-door.md` rows FD5, FD8a, FD8b (and FD6, FD9, FD10, FD11 as exclusions) | status and the not-provided list | yes |
| `docs/BACKLOG.md` item 21 | plan P6 | yes |
| `docs/reviews/2026-12-05-view-specs-and-graph.md` | S24, S25, plan P1–P3, P9 | yes |
| `docs/MOCK_SQUAD.md` item 6 (deep links by view-spec scheme) | out of scope here (FD13) | named only |

Not read: the provider seam's own code beyond the cut handling, `docs/VIEWS.md` (sessions and containment; a different block), the CSS.

## 2. Conflicts between sources and the code

| # | where | conflict | settled |
|---|---|---|---|
| C1 | EXTENSIONS.md, view specification table | says `budget` has "optional `rows` and `chars`"; the code (and the Graphs section) also accept `edges` (0 to 400) | the code; S9 |
| C2 | EXTENSIONS.md | says the title, lines and badges have "a 12-field limit"; the code enforces at most 11 `lines` and a total of 12 selectors with the title | the code; S8 |
| C3 | EXTENSIONS.md | says graph fields apply under `graph@1`; the code validates them on every view whatever the renderer | the code; S10 |
| C4 | S22 as first drafted ("never fails") vs the code | a null `links` entry threw | fixed in `src/graph.js` (S25, T12); EXTENSIONS.md and the old review doc did not state the precondition |

## 3. Gaps no source covers

* No requirement identifiers exist for this block (the table in REQUIREMENTS.md has none for extensions or views-by-spec).
* Pixel bounds (S24): not stated anywhere before the review; T12 records the current size until the owner decides a cap.
* Pin behaviour for contributions (S32) is asserted by EXTENSIONS.md only; no test.
* The validity of a stored manifest across viewer versions (a `view-spec-2`) has no stated policy.

## 4. Removal ledger

Carried out on the block's acceptance: `docs/EXTENSIONS.md` is deleted, and `docs/MODULES.md`, `docs/RESUME.md`, `docs/VIEWER.md`, `README.md` and
`fixtures/README.md` point here.

| old text still standing | lines | remove when | replaced by | log home |
|---|---:|---|---|---|
| `docs/INTEGRATION.md` "Unreleased / since v0.5.0" (entry "Viewer declarations") | 2 | the release that carries it is cut | consumer.md section 8 | `CHANGELOG.md` (the version index over INTEGRATION's entries) |
| `docs/DECISIONS.md` section 9, the Fabric W7 row | 1 | design D1 settles with Fabric (plan P8) | design.md D1 | `docs/DECISIONS.md` section 9 |
| `docs/reviews/2026-12-05-view-specs-and-graph.md` | 28 | plan P3 is closed or declined | plan.md | none (a dated review record) |
