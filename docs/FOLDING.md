# Folding: one model for what a view hides, how much it says about it, and how an agent asks for more

Status: design, partly built (F0, M1-M3, F2; M4, F3 and O1 in part: [BACKLOG.md](BACKLOG.md) lists what is open). Section 2 reviews the code before F0. Requirements: R-FOLD in [REQUIREMENTS.md](REQUIREMENTS.md). Order of work:
section 9 and [BACKLOG.md](BACKLOG.md). The views it generalises are in [CANVAS.md](CANVAS.md) ("Folded views and reads"); the outline it reads is
[block discovery](clean/block-discovery/README.md); who decides what is shown is its design D6 and R-BLK-12. Where texts come from (the source seam) and other
layers in a view (overlays inline): section 13.

## 1. The owner's words (2026-12-02, verbatim)

> Agreed, région folding should be supported as a core feature which needs to be made solid. For the virtual regions there could be need to support some
> region annotation, so to give more context than a comment. For example if we collapse an entire class scope we could fold it to still list the public
> function names,types. This could be worth considering as to having full folds, and summarised folds of differing levels. So for example for core math block
> for a 3d game would be on a high detail summarisation state for the fold. The agent can request a fold expansion but potentially increasing a large folds
> summarisation detail is another option, to allow enumerating the functions or types in a class or names pace etc whatever the block type. It's possible the
> summarisation Is also just catered for by the folding as a whole, just the folding doesn't just have to be inside the blocks but on boilerplate fluff,
> private code block region etc. Making use of a token efficient syntax may be a potential dogfood squad harness job to iterate and recourse on ideas, how best
> to use "..." to indicate content is missing but allow an agent to request that content.

Read as: folding is core and must be solid; a fold is not only "hidden or shown" but has **levels of summary**; the target is **any block or range**
(class, namespace, private section, boilerplate), not only function bodies; an agent can **expand** a fold or **raise its detail**; some regions carry
**annotations** richer than a comment; the elision syntax is chosen **by measurement** in the squad harness.

## 2. `regionView` reviewed (HEAD `15ba68b`)

`regionView(path, text, open)` (`lib/src/outline.cpp:272-290`) nests marker regions over the path's outline (`nestInMarkerRegions`, `lib/src/blocks.cpp:571-615`),
folds every region outside `open` to one line naming its functions, and inside a region that holds an opened name folds each function body. It passes its
one test (`region-fold-full-file`, `lib/tests/test_outline.cpp:277-296`), which covers JavaScript, two flat regions and leaf names only. Read in code, not run:

| # | defect | where | test that should fail today | status |
|---|---|---|---|---|
| 1 | **Views and claims see different regions.** The view nests over the provider's outline, so a marker inside a function body is dropped (`insideBlock`); claims nest over an empty outline (`nestInMarkerRegions({}, before)`), so the same marker is a region there. One text, two region sets, depending on the caller (against R-BLK-11). | `outline.cpp:275`, `blocks.cpp:573-575,586`, `claims.cpp:539` | `region-set-same-for-every-caller` | Fixed in F0 (`test_claims` `region-set-same-for-every-caller`) |
| 2 | **An unnamed `// #region` re-pairs the markers.** `// #region` with no name is not a begin (the begin test needs the trailing space, and trailing blanks are trimmed first), but its `// #endregion` is an end, so it closes the enclosing region early; the real end then closes nothing. | `blocks.cpp:584-585,595-602` | `region-unnamed-marker-keeps-pairing` | Fixed in F0 |
| 3 | **`// #endregion name` is not checked** against the region it closes: mismatched nesting is accepted silently. | `blocks.cpp:585,597-602` | `region-endregion-name-mismatch-partial` | Fixed in F0 |
| 4 | **Only `// #region` is a marker.** `//#region` (VS Code's own TypeScript and JavaScript form), Python `# region` / `#region`, C# `#region`, C++ `#pragma region`, `<!-- #region -->`, `/* #region */` are not read, so Python, C#, HTML and CSS files have no regions, in views or claims, and nothing reports it. | `blocks.cpp:585` | `region-markers-per-comment-style` | Fixed in F0 |
| 5 | **Opening by qualified name never works.** `named` compares the leaf `n.name` (braces set it to the leaf, `blocks.cpp:294`) with the request, then the leaf of the leaf: `Parser::term` matches nothing. The K0 brief's `app.core.startLoop` (region-qualified) is not supported either. `sectionView` accepts qualified names, so the two views disagree. | `outline.cpp:236-239` | `region-view-opens-qualified-name` | Fixed in F0 |
| 6 | **Names are ambiguous and nothing says so.** A bare name opens every function of that name in every region and any region of that name (a function and a region sharing a name both open); two regions with one name are both opened, and a claim on `path#name` covers both. | `outline.cpp:238`, `claims.cpp:546` | `region-duplicate-name-reported` | Fixed in F0 |
| 7 | **Two nesting rules.** Claims nest by dotted prefix (`app.games` holds `app.games.racer` wherever it is written); the view nests by position. A region `app.games.racer` written outside `app.games` is covered by a claim on `app.games` but not opened with it. | `claims.cpp:183-188`, `blocks.cpp:607-610` | `region-nesting-dotted-agrees-with-position` | Fixed in part in F0 (reported; claims still nest by name) |
| 8 | **Folds that save nothing.** A one-line body becomes a one-line fold marker, longer than the line it hides; the test pins it (`(1 lines folded: 7-7; stopLoop)`). An empty region (its two marker lines) folds to one line. R-VIEW-2 says bodies of one or two lines never fold. Also "1 lines". | `outline.cpp:259,265,283`; `test_outline.cpp:294` | `region-view-never-folds-short-bodies` | Fixed in F0 (`region-fold-full-file` changed) |
| 9 | **Python bodies lose their last line.** The view hides `bodyFrom..bodyTo-1` for every language; for `indent@2` `bodyTo` is the last body line, which must be hidden too. Latent until defect 4 lets Python have regions. | `outline.cpp:259` | `region-view-python-folds-whole-body` | Fixed in F0 |
| 10 | **`partial` is dropped.** An unbalanced, mismatched or cut marker makes the outline partial, and the view shows the file as if nothing were wrong (a region whose end sits inside a function is silently not a region). Separately, `nestInMarkerRegions` drops a node a region boundary cuts (`if (!placeInRegion(...)) partial = true`), so it is neither listed nor openable; unreachable from the view today, reachable for any outline whose nodes overlap markers. | `outline.cpp:275-289`, `blocks.cpp:610-612` | `region-view-reports-partial` | Fixed in F0 |
| 11 | **Markers in comments and strings count.** A `// #region` line inside a `/* */` comment or a multi-line string is a marker (R-BLK-5 not met for markers). | `blocks.cpp:578-586` | `region-marker-in-comment-or-string-ignored` | Fixed in F0 |
| 12 | **The name is the whole rest of the line.** `// #region app.core loop and timers` names the region `app.core loop and timers`, so claims by dotted name and opening by name break as soon as an author adds a description (the usual editor convention is free text after the marker). Trailing tabs stay in the name (only blanks and CR are trimmed). | `blocks.cpp:584,590` | `region-name-first-word-rest-description` | Fixed in F0 |
| 13 | **The fold label is unbounded and flat.** A folded region lists every function name of every nested region in one line, with no cap and without the nested regions' own names; an unnamed function folds with an empty label (`; )`). | `outline.cpp:246-252,259,265` | `region-label-capped-and-nested` | Fixed in F0; capped labels in §4.2, tested by `region-label-capped-and-nested` |
| 14 | **A region cannot be read by name.** `answerRead` resolves `SYMBOL` over `foldRegions` (functions only), so `=== READ: a.js SYMBOL app.core ===` answers "no function named"; and `regionView` has no footer saying how to ask (`foldedView` has one, `outline.cpp:219`). | `outline.cpp:219,329` | `read-symbol-opens-region` | Fixed in F0 |
| 15 | **CRLF leaks.** Lines keep their CR (`scan::splitViews` keeps it), so view rows end `\r\n` while fold rows end `\n`. Shared with the other views. | `outline.cpp:287` | `region-view-crlf-rows` | Open for the older views |
| 16 | **The fold line is a contract nobody owns.** Sub0Squad's `compactFolds` parses it with a regex and replaces it with `... B5 ...`, dropping the label: in its compact modes region names and their function lists vanish. A change of wording here silently breaks it. | Sub0Squad `src/canvas_agent.cpp:145-152` | `fold-view-structured-matches-text` (here); the squad's `compact-folds-keep-label` | Open — F1 (structured folds) |

Worst, in order: 1 (two region sets), 2 and 3 (silent re-pairing, which moves claim boundaries), 5 and 6 (cannot name what to open), 4 (most languages
have no regions), 8 (contradicts R-VIEW-2).

**As fixed (2026-12-02, slice F0):** defects 1 to 6, 8 to 14 are fixed and tested (`test_outline`, `test_claims`). Left: 7 in part (a region written outside the
one its dotted name puts it in is now reported; claims still nest by name), 15 for the older views. F1 addresses 16 with structured folds. Known limits of the marker
reader: a `/*` inside a script regular expression opens a comment to it, and multi-line strings of languages other than script and Python are not followed.

## 3. What the outline providers can supply

The default projection contains the blocks used for identity and replay. Ask the same provider for `OutlineDetail::foldTargets` to expose
larger regions and declarations without changing the base block names and ranges. Markdown fold targets nest by heading
depth. Markdown identity blocks keep their existing flat headings and anchors. Marker regions have their own nesting pass.

| Fold target or detail | `treesitter-cpp` and `treesitter-c` (C, C++); the other brace languages (block discovery spec, section 5) | `treesitter-python@3` (Python) | `markdown@2` fold targets |
|---|---|---|---|
| Functions and methods | Existing function blocks and their signatures | `def` and `async def`, with decorators | |
| Containers | Named class, struct, namespace, interface and enum headers | Nested class headers | Headings |
| Member detail | Explicit access labels (C++ only), function declarations and simple fields | Function blocks grouped under their class | |
| Leading boilerplate | Comment and include runs | Comment and import runs | |

Signatures come from the name line. The structural projection groups the blocks but preserves the provider's identities. A before/after Git
browse walk at `4090ca7` returned byte-identical results across 763 files, 143 folders and 3,258 blocks. The provider tests check containment
and valid ranges on truncated input.

## 4. The model

A view is the file with a set of **folds**. A fold is `(target, level)`. The view is computed from (text, outline, annotations, policy, requests, budget) and
nothing else, and writes nothing (R-BLK-12, R-FOLD-1).

### 4.1 Targets

A target is a span that can be shown at less than full detail:

| target | from | name used to address it |
|---|---|---|
| marker region | the marker grammar (one reader for every caller, R-FOLD-2) | its region path: `app.core` |
| namespace, module, class, struct, enum, interface | provider container nodes (F2) | qualified: `core::math::Vec3` |
| function, method | providers (today) | qualified, or region-qualified `app.core/startLoop` |
| access section (`private:` to the next label or the end) | braces, from access labels (F2) | `Vec3/private` |
| boilerplate range: licence header, include or import block, generated code | a small classifier over the outline gaps (F2): the leading comment block; a run of `#include` / `import` / `using` lines | `#header`, `#includes` |
| volatile region | a store record anchored to a range (4.6) | its record name |
| any line range | a request | `12-40` |

Targets nest; a target's children are the targets inside it. Line ranges and volatile regions may cut a function (that is their point); a fold of such a range
renders as a range fold inside the function, never as a change to what the function is.

### 4.2 Detail levels

Five levels, ordered; each shows everything the one below shows (R-FOLD-6). Line numbers are always the file's.

| level | shows | region, namespace, class | function | access section, boilerplate | Markdown heading |
|---|---|---|---|---|---|---|
| **L0 line** | one elision line: range, line count, kind and name, then a few definitions and what else it holds, counted | `file a.cpp: Box, Mode, run, +2 more; 3 #includes` | `startLoop` | `access private: Box::value_`; an include block lists its includes | heading label and span |
| **L1 names** | every definition in source order, capped; includes, imports and defines by name | `file a.cpp: #include a.hpp, string; n::Box{value, run}, Mode{on, off}` | the signature line, body elided (today's fold) | the member names | heading and its child titles |
| **L2 signatures** | the real signature lines of the children, numbered, each child at L1; nested containers at L1 | the class line, each member signature, the closing line | L1 plus its doc comment | each declaration line | heading and summarized child sections |
| **L3 declarations** | every line that is not a function body: fields, types, comments, signatures (today's `sectionView` inside the target) | all of it but bodies | L2 plus nested functions' signatures (lambdas, local `def`) | whole | local prose with child sections summarized |
| **L4 full** | the lines as they are | whole | whole | whole | whole section including descendants |

**What a row names** (owner, 2026-12-10: a thing must be findable by name without expanding everything; `lib/src/fold_labels.hpp`). A row is what it
folds, then its contents. Definitions are flattened through namespaces, control blocks and access sections and written relative to the row's owner; a
type, or a definition holding others on its own line, lists its members in braces (`Box{value, run}`), including second declarators (`int first, last;`),
enumerators and one-line methods. A row of lines with no definition lists what they include, import or define (`#include a, b; #define X`), else shows
their first line of text. Caps: 3 definitions and 80 bytes at one line; 16 names and 240 bytes at names; 6 members; 48 bytes an item; the rest counted
(`+N more`). Python module assignments and top-level JavaScript constants are named, as C++ aliases and `typedef`s are.

Adjacent levels can produce identical rows. The logical level still changes when adjusted. The structured planner folds nonempty callable
bodies by default. Use `autoExpandBodyLines` for a view that keeps short bodies visible. The legacy callable and region presets retain their own
short-body policies while their consumers migrate to `FoldSpec`.

The source-backed API is `foldView(source, files, spec)`, where each `FileRef` carries its own revision. It returns ordered file results with
presence, source rows and fold records. A file path can be addressed as a target. An expand request can open an inclusive line range, including
one that crosses a fold boundary. When provided, a region qualifier is part of the fold's address. `foldViewCost` counts precisely the bytes
written by the shared renderer without building the output string. `test_folding` checks level nesting, request scoping, line ranges and cost.
`test_git_source` compares the five renderings from memory, a worktree and Git (both access paths when libgit2 is enabled).
The `fold view` Sub0Perf rows measure pinned-file planning and rendered byte counting independently.
On a local Linux sample with five interleaved rounds of the seeded 100,000-line corpus, the medians were 14.59 ms
for planning and 2.24 ms for byte counting. The host has no accepted timing baseline.

### 4.3 Default level policy

A policy is data: an ordered list of rules `{match, level, floor, priority}`, where `match` is a kind, a name pattern, a region path, a tag from an annotation,
or "the task's targets". `floor` is the lowest level the budget may push a target to; `priority` orders who gives up detail first. Precedence, highest first:

1. the agent's requests in this session (4.4);
2. the task: what the consumer passes (a plan item's region at L4, the regions it calls into at L2, the rest at L1);
3. annotations, store records before in-text markers (4.6);
4. the document's default policy (a store record or `.sub0canvas/config.json`, as identity granularity is, block discovery spec section 7);
5. the built-in default: regions and containers L1, functions L1, boilerplate L0, the focus L4.

The owner's example is a rule `{match: region core.math, level: L2, floor: L1, priority: high}`: the 3D game's maths always shows its signatures and never
drops below names.

### 4.4 Requests

A structural request addresses a **scope** by its native outline target. Scope ancestry comes from the outline traversal.
A **source range** is a revision-bound interval used for precise source reads. Two scopes may have equal source ranges.

- **Set fold level** sends `{"target":"src/routes.py#Route/*","fold":"names"}`. The level is absolute. Use `{"reveal":"8-9"}` for a positional read.
  A plain target selects itself. The outline suffix `#*` selects a file's immediate children and `#**` selects the file and all descendants.
  For named scopes, `#Route/*` selects immediate children and `#Route/**` includes the named scope and all descendants. Resolution follows outline ancestry.
  Existing `setFoldLevel` and `revealSourceRange` requests still work. Use the explicit `scope` form to address a literal name that ends in a wildcard suffix.
- Existing clients can send `summary` for an absolute level or `adjust` with signed `steps`. The planner saturates an adjustment at Line and Full.
  An optional `fromLevel` declares a common reference level for mixed-detail projections. The planner accepts one through four levels in either direction
  and treats zero as a no-op. A mixed-detail projection requires an explicit reference or an exact summary.
- **Unfold** uses the existing `detail` request to reveal the next visible context. It can skip levels that render alike. **Full unfold** uses
  `expand` to recursively open a named scope or reveal an exact numeric source range.
- **Undo scope change** restores prior view state. It is independent of lowering a level.
- `apply` can be `target`, `children`, or `subtree` for `summary` and `adjust`. Explicit application updates just those scopes.
  A collapsed parent masks its children's levels, which persist until the parent opens. Each child adjustment uses its pre-request level.
  Omit `apply` for the existing request semantics.

Missing and ambiguous targets receive diagnostics. These are session view actions. The source and event refresh delta has a separate lifecycle.
The lab keeps an editable action history and shows each command with its own replay input. Its current view request removes commands only after a replay
matches the same rows, notices, and reported levels. A saved projection may omit hidden grades, so it drops only absolute assignments superseded by a later
assignment to the same target and scope. The normalizer runs when the raw request is inspected.

For the CLI and SDK JSON folding entry points, `textFormat: "ranges"` prints folded spans as `8-9| __init__`. A one-line fold still uses a range
such as `8-8|`. The `lineNumbers` setting takes `all`, `nonWhitespace`, or `folds`. It applies to visible source rows. Fold ranges always carry coordinates, and
the structured rows retain every coordinate. The default renderer stays descriptive with all source lines numbered. The text options affect presentation;
they use the same folding policy and budget.

The terminal command reads its source file directly. Use `sub0canvas fold FILE context` for the signatures/headings level,
`--fold TARGET LEVEL` to add an absolute setting, or `--reveal FIRST-LAST` to show a source range. The CLI and JSON adapter call
the same planner. Each command renders its input request from the specified file, so a team can replay it without hidden session state.

### 4.5 The budget picks levels deterministically

The planner measures the output in the selected text format. The per-file budget and the combined workspace budget are independent.
The latter covers content across the pinned file batch. File headers, diagnostics and overlays are outside the content allowance.
A saved view measures the clipped projection so text outside the selection cannot consume its allowance.

The ranked budget pass resolves explicit unfolds to source intervals. A sweep assigns each visible row its latest covering request.
Candidates cover contiguous rows with equal priority. Background runs are offered in bounded chunks so a small shortage need not close a long run.
The pass folds unrequested context first, then older requests before newer ones.
Within each priority it tries the biggest byte savings first, breaking ties by file and source order. Adjacent reductions can merge,
but a projection gap is a hard boundary. The pass measures the original rows once, updates the total by byte deltas, and materializes the
result once. If no candidate can meet the allowance, the minimum is a single summary per contiguous visible range.

The native `workspaceBudget` option uses the same pass as a per-file unfold and a saved projection. The terminal accepts repeated
`--file FILE` operands and `--workspace-budget BYTES`. Explicit reads can be qualified, for example `--reveal 'src/routes.py#7-9'`.
Native callers can set the background chunk size through `FoldBudgetPolicy`. The native audit and JSON `budgetAudit: true` report the original and final content bytes, rows examined, candidate count, and ordered
reductions with intervals, priorities and before/after costs. A native consumer can pass ranked demands to `budgetFoldViews` directly.

**Follow-up.** Keep the ranked pass as the cost-accounting layer for finer summary candidates, pinned floors, and distance from focus.
Cache costs and update only affected scopes after an action across workspace revisions. The 1,000-file Sub0Perf workload gates rows
examined, candidate count, content bytes and retention of the demanded range.

The planned policy picker below uses a per-target cost. Cost is the rendered size of a target at a level, in characters (pure, no tokenizer in the library); a consumer that has a tokenizer passes a cost function,
which must be pure. Given a budget:

1. Every target starts at its policy level (4.3); requested targets are fixed at what was asked.
2. While over budget: lower the target with the lowest `(priority, distance from focus and requested targets, -saving, first line, name)` by one level,
   never below its floor. When every target is at its floor, adjacent L0 siblings merge into their parent's L0. If still over, render it and report "over
   budget by n" with the view.
3. While under budget: raise targets in the reverse order, one level at a time, while the next step fits.

The order is total (it ends on line and name), so the same inputs give the same levels and bytes (R-FOLD-9). It is one pass per level change over a sorted
list: `O(t log t)` for `t` targets, within the outline's linear cost for real files.

### 4.6 Annotations

An annotation says more than a comment: a one-line summary, what the target provides, its default level and floor, tags (`core`, `stable`, `generated`),
its owner. Two carriers, one record shape:

| carrier | written by | survives | seen by | use for |
|---|---|---|---|---|
| **in-text**, on the marker line: `// #region core.math  provides: Vec3, dot, cross; fold: signatures` (the name is the first word, the rest is description and `key: value` fields; defect 12) | an author, through a commit | as the text does | every reader, reviewed and versioned | authored, lasting facts: what a region provides, its default level |
| **store record** in an `annotation` layer, anchored by a `SourceAnchor` (text quote, revision, block id; `anchor.hpp`) to a block or a range | an agent or a person, without touching the text | edits, by anchor resolution; marked stale when the block's content changes since the summary's revision | readers of that layer | generated summaries, task-local notes, **volatile regions** |

A volatile region (BACKLOG, "volatile regions") is a store record with a name and an anchored range and no summary: it folds, opens and is claimed as a marker
region is, and goes with the run. An annotation is the same record with fields. Neither is ever a block in the identity index (R-FOLD-14). A view shows a
record's summary only while its anchor resolves at the shown revision, with the revision it was written at (`summary r12`) when that differs; an
unresolved one is dropped and counted in the view's report (R-FOLD-11). Writing an annotation is an explicit operation with its own event; no fold or
request writes one.

### Structured level results

The structured full-file response includes a `levelResult` for the file and for scopes with a requested level. It reports `requested`,
`outcome` and, when one grade describes the displayed scope, `effective`. Outcomes are `applied`, `hiddenByAncestor`, `budgetRefused`
(a full-file request was refused before it changed the view), and `budgetReduced` (the budget reduced the projection). A partially
trimmed or masked scope can have no effective grade. The existing `level` remains available to drive the viewer controls.
Cropped saved views still need to carry these results across the selected spans.

## 5. Elision syntax: three candidates, one example

The file (`math.hpp`):

```
 1  #pragma once
 2  #include <cmath>
 3  // #region core.math  provides: Vec3; fold: names
 4  namespace core::math {
 5  struct Vec3 {
 6      float x, y, z;
 7      float dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }
 8      Vec3 cross(const Vec3& o) const
 9      {
10          return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x};
11      }
12  private:
13      static float clampUnit(float v);
14  };
15  }  // namespace core::math
16  // #endregion
```

`core.math` at L1 (public names), and the request to raise it to signatures, then to expand it:

**A, today's line, extended** (verbose, self-describing, numbered):
```
   1| #pragma once
   2| #include <cmath>
      ... (14 lines folded: 3-16; region core.math: struct Vec3; dot, cross)
=== READ: math.hpp SYMBOL core.math signatures ===        === READ: math.hpp SYMBOL core.math ===
```

**B, short reference ids** (Sub0Squad's `SUB0SQUAD_FOLDS=compact-count` arm, with the label kept):
```
   1| #pragma once
   2| #include <cmath>
…R1@14 core.math: Vec3{dot cross}
MORE R1        READ R1
```

**C, numbering gaps and an inline ellipsis, addressed by name** (the gap in line numbers is the elision; the ellipsis sits where the body was):
```
 1 #pragma once
 2 #include <cmath>
 3 // #region core.math …14: Vec3{dot cross}
MORE core.math        OPEN core.math
```

At L2 the same three differ mostly in the marker for each body: A `      ... (4 lines folded: 8-11; cross)`, B `…R3@4`, C the signature line followed by
the next shown number (`8 Vec3 cross(const Vec3& o) const …` then `12 private:`).

**How to compare them (a later dogfood job in Sub0Squad, slice F7).** Sub0Squad's one-seed run (its `canvas-reasoning-workflow.md`, "Folded source
syntax experiment") changed the marker and the read command together and saw neither compact worker read at all; so:

* **Offline, deterministic, here:** token counts of each syntax over a fixed corpus (this repository's sources and the T0 fixtures) at fixed levels, counted
  with the engine's tokenizer and in characters; a table per level. Cheap; it says what each syntax costs, not whether a model uses it.
* **Online, in the squad harness:** paired seeds (at least five per arm), one variable at a time (marker with the request verb fixed, then the verb), the same
  read allowance and stage guidance. Measured per arm: prompt tokens (PP) and generated tokens (TG); requests issued; **requests that are correct** (the target
  exists in the view and holds a line the accepted fix changed); unknown or ambiguous targets; fold markers copied into edits (R-EDIT-4); accepted runs.
* **Decision rule:** a syntax replaces A only when accepted runs are not worse and correct requests are not fewer, and it costs fewer tokens; otherwise A stays.
  The winner is pinned as an R-REN rendering (R-FOLD-13).

## 6. What stays true

* **R-BLK-12.** Levels, requests and budgets are view parameters. The outline, the identities and the history are the same whatever was asked; the test
  is the existing R-BLK-11 check extended to every view preset and every level (`fold-never-moves-a-block`).
* **One marker reader.** Views, claims and the block index call one function for marker regions, with one nesting rule (defects 1, 7).
* **Structured output.** A view returns its folds as data (`target, from, to, level, label`) beside the text, so a consumer maps a request to lines without
  parsing the text (defect 16).

## 7. Not decided here

The tokenizer used by the offline count (the engine's own, recorded with the numbers); whether the boilerplate classifier is data (a declarative rule set) or code first; how a tree-sitter provider (D3) maps its container and access nodes onto the same targets (it should be a provider change
only).

## 8. Owner choices (default in bold)

| # | choice | default | alternative |
|---|---|---|---|
| 1 | the level set | **five: line, names, signatures, declarations, full** | three: line, signatures, full |
| 2 | a marker's name | **the first word; the rest is description and `key: value` fields** | the whole rest of the line (today) |
| 3 | region nesting | **position in the text; a dotted name that disagrees is reported** | dotted prefix (claims today) |
| 4 | duplicate region names in one file | **partial; the bare name is refused naming both lines** | allowed, addressed as `name#2` |
| 5 | annotation carrier | **both: in-text for authored facts, store records for generated summaries and volatile regions** | store records only (text untouched) |
| 6 | budget unit in the library | **characters, with an optional pure cost function from the consumer** | a tokenizer in the library |
| 7 | request verbs | **`READ <target> [level]` (expand, or to a level) and `MORE <target>` (one level up)** | separate `EXPAND` / `DETAIL` verbs |
| 8 | visibility at L1 and L2 for a class outside the task | **public members only** | all members |
| 9 | code outside every region in `regionView` | **folded by the default policy under a budget** | never folded (today) |
| 10 | a `collapse` request | **not now** (budget is the consumer's) | yes, to give budget back |
| 11 | model-written summaries | **allowed as store records with writer and revision, off unless the policy enables them** | authored only |

## 9. Slices, in order

Each: test written first and seen failing; quick tier green; no consumer change needed unless said. F0 is done (section 2). The source seam and layers
amend M2, M4, F1, F3 and F4 and add O1 (overlays inline) and O2 (layers folded at levels): section 13.3, which also gives the whole order. Folding tests run over the sandbox, not this repository's own sources ([TESTING.md](TESTING.md#the-folding-sandbox)).

| slice | what | test (`test_outline` unless named) | switch |
|---|---|---|---|
| **F0** | Fix the section 2 defects: one marker reader for views and claims (comment styles, unnamed and named ends, name = first word, comments and strings skipped, duplicates and mismatches reported, no dropped node); `regionView` opens qualified and region-qualified names, refuses ambiguous ones, never folds under three lines, folds Python bodies whole, caps labels, reports `partial`, ends with the request footer; `answerRead` reads a region by name | the sixteen named in section 2 (`test_claims` for `region-set-same-for-every-caller` and `region-nesting-dotted-agrees-with-position`); `region-fold-full-file` changed for defect 8 | none: `regionView` has no caller; claims change only for texts with the faulty markers |
| **F1** | A view returns its folds as data beside the text; the fold line pinned as an R-REN rendering | `fold-view-structured-matches-text` | none (additive); Sub0Squad's `compactFolds` moves to the data behind its `SUB0SQUAD_FOLDS` |
| **F2** | Container nodes (class, struct, namespace, enum; Python `class`), access sections, declarations without bodies, boilerplate ranges, from the built-in providers | `container-nodes-identities-unchanged` (the identity projection and folding tests preserve names and ranges, as D0's dump) | none, gated by the byte-identical dump |
| **F3** | `foldView(path, text, spec)` with the five levels and the two requests; the three existing views become presets of it | `fold-levels-superset`, `more-raises-one-level`, `fold-never-moves-a-block`, `file-target-line-and-names` (section 11.8) | none in Canvas; Sub0Squad behind `SUB0SQUAD_FOLDS=levels` |
| **F4** | The deterministic budget picker | `fold-budget-deterministic` (same bytes twice, fits whenever the all-floor view fits, reports otherwise) | none |
| **F5** | Policy as data and in-text annotations on markers | `fold-policy-precedence` | none |
| **F6** | Store annotations and volatile regions anchored by `SourceAnchor` | `anchored-annotation-follows-edit`, `volatile-region-folds-like-marker` (`test_claims`: claimable) | consumer side `SUB0SQUAD_STORE=1` |
| **F7** | The syntax comparison of section 5 (Sub0Squad dogfood job); the offline token table here | offline: a `Sub0Canvas_Bench` metrics row per syntax and level; online: the squad's paired-seed scenario | `SUB0SQUAD_FOLDS=<arm>` |
| **F8** | One surface: folder and file as targets, runs, path-qualified addresses, the tree order, file summaries (section 11) | `test_outline` `surface-view-runs-and-addresses`, `surface-view-deterministic-order`, `surface-file-summary-stale-marked`; metric `surface-view-cost-proportional` | none in Canvas (a new function); Sub0Squad behind `SUB0SQUAD_FOLDS=surface`; the viewer as a view definition |

## 10. Prior art (searched 2026-12-02)

**Our own spikes (Sub0Squad).** The first slice (commit `367194e`, 2026-11-11, its `docs/FOLDED_VIEWS.md` of that commit) took the budgeted outline from
Aider's repository map, the window with an explicit move request from SWE-agent, and expand-on-demand from editor folding. A later smoke run saw the same ranges
read again and again and a fold marker copied into a search edit; reads now stay open in the view.

The syntax comparison (its `docs/sessions/canvas-reasoning-workflow.md`, "Folded source syntax experiment"; **one seed, one model, and the marker and the read
command changed together**, so it decides nothing about either alone):

| display | behaviour | read replies | prompt tokens | generated tokens |
|---|---|---:|---:|---:|
| `... (N lines folded: a-b; name)` | 16/16, on the second candidate | 2 | 34,713 | 4,223 |
| `... B5 ...` | 15/16 | 0 | 32,666 | 5,074 |
| `...(B5@5lines)...` | 15/16 | 0 | 31,299 | 4,933 |

For section 5: the short-id arms saved prompt tokens and their workers **never asked to expand**. So the comparison must vary the marker with the request
wording fixed, and count requests made, not only tokens. Its first compact run silently measured the standard arm because the switch did not reach the worker:
each arm must be checked in the view actually sent.

**Public work** (web pages read by a small search agent; not re-checked here):
* [Aider's repository map](https://aider.chat/docs/repomap.html): ranked definitions and signatures sized to a token budget.
* [LSP 3.17 `FoldingRange`](https://microsoft.github.io/language-server-protocol/specifications/lsp/3.17/specification/): ranges with a kind (comment,
  imports, region) and an optional `collapsedText`, a ready shape for folds returned as data (section 6).
* [SWE-agent](https://arxiv.org/abs/2405.15793) (abstract only read) and [SWE-Pruner](https://arxiv.org/abs/2601.16746) (abstract only; learned pruning, not
  skeletons).
* No published comparison of elision markers, of detail levels against a token budget, or of models copying markers into edits was found. The search was short:
  that is not proof there is none.

## 11. One surface: the project as a flattened view

The owner's words (2026-12-02, verbatim):

> We also should include an expanded view for the canvas, but to be considered if it fits now or later. This is that the canvas is a singular surface, files
> are part of that surface and not swperate canvas entities. So what I mean is that a view of a single file in a project would also include the other files in
> that project, just folded down to just the filename or folder, potentially with file summaries. So for multi file workflows the canvas view would have the
> files the agent is working on expanded in view and the files in-between folded via virtual blocks for compactness and so forth. It's similar to the viewer
> where you select a file to view, but as a flattened canvas, same content, just unified view.

Read as: **folder** and **file** are fold targets above the ones of 4.1, with the same levels; the task's files are open and everything else folds to its name
(and a summary when there is one); consecutive files the task does not touch collapse into one derived line; the content is what the viewer's tree and file pane
show, in one column. Nothing in the document changes: the surface is a view (R-FOLD-1).

**Clarified by the owner (2026-12-02):** "this means the multi file and single file canvas view that the squad uses is somewhat very similar." So there is
**one view**, over a set of files, and a single file is that set with one member. This brings one part of the surface forward from F8: **F3's `foldView` takes a
list of files from the start** (each fold record already carries its path, 11.8), and the squad calls it the same way for one file or several. Folder targets,
collapsed runs and summaries stay in F8. Where the sections below say a view of one file is built first, read it as a list of one.

### 11.0 Removing what the one view replaces

Owner, same day: keep a clean ship and remove tech debt as the backbone improves. Each removal belongs to the slice that makes it possible:

| replaced | by | slice |
|---|---|---|
| `foldedView`, `sectionView`, `regionView` as separate renderers | presets of `foldView`, then the callers move and the three functions go | F3, removed once Sub0Squad has moved |
| the `bool python` parameters | the language chosen from the path | F3 |
| Sub0Squad's regex over the fold line (`compactFolds`) | folds returned as data | F1 |

### 11.1 What exists (verified in code at `4a17ff0`)

| part | state | where |
|---|---|---|
| many files in one canvas | built: per-file revisions and transactions, `paths()` sorted by full path, `files()` | `canvas.hpp:28-34`, `:63-91` (`:81`, `:83`) |
| a folder tree with counts | built in the query layer: `Folder` keeps subfolders, files and `filesBelow` as files are added, so a listing never counts what it does not list | `query.hpp:83-88`, `query.cpp:165` |
| paged folder listing | built: `tree` answers folders then files by name, cursor the last name, page sizes as policy, `visited` as the cost metric | `query.cpp:330-375`, `query.hpp:45`, `:129-132` |
| a scope of many files at one position | built: `pinAtTip(canvas, prefixes)` pins every file under the prefixes, one override per file; `inScope`; a view's `scope` | `view.hpp:35-49`, `:55`, `:111` |
| reads | one path at a time (`Session::read`); a READ of a path alone answers the outline | `session.hpp:204`, `outline.hpp:46-52` |
| folded views | one file each (`foldedView`, `sectionView`, `regionView`) | `outline.hpp:35`, `:39`, `:44` |
| claims | on a file or `path#region`; `applyWithinClaims` checks one transaction, one file | `claims.hpp:39-41`, `:122` |
| a view over many files | built for a list of files: `foldView(source, files, spec)` plans each pinned file and `workspaceBudget` shares one allowance across them (4.5) | `outline.hpp` `foldView` |
| ranked workspace budget and picker | built (4.5): recent requests ahead of background context, byte-ranked reductions, audit | `fold_budget.hpp`, `budgetFoldViews` |
| folder, file and run targets, a root on a request | built in the library and `sub0canvas fold --request` (`root`, `documents`, `requests`): `foldProject` over `DocumentSource::list`, one batch read for the files shown. Also `sub0canvas fold DIR` over git or a directory, and the server's `fold` over a view. Not built: file summaries (11.7), the picker's tree-distance key (11.6), expanding a run by address | `fold_project.cpp`, `fold.cpp`, `fold_tool.cpp`, `test_folding` |
| the viewer's root (proof of concept) | built: Canvas mode picks the root (file, folder, project) and a level per folder or file, and draws the rows the server answers; the raw view is that answer's text. Left: summaries, expanding a run | `src/view.js` `rootView`, `src/fold-model.js`, [VIEWER.md](VIEWER.md#canvas-or-raw) |

So the tree, the per-file pins, the per-file views and the shared budget exist; what is missing is one rendering that walks the tree from a root and calls the
per-file view for each open file. The folder listing a closed folder needs (11.6) is `DocumentSource::list` over a scope, which reads no file bodies.

### 11.2 Folder and file as targets

They nest above the targets of 4.1: folder, then file, then region, namespace and class, then function. Same five levels, each a superset of the one below:

| level | folder | file |
|---|---|---|
| **L0 line** | `src/net/  14 files` (the count is the listing's) | `src/net/http.cpp` (the name alone: a line count needs the text, and an L0 file reads none, 11.6) |
| **L1 names** | L0 plus its children's names, subfolders first, capped (`+12 more`) | L0 plus its summary (11.7) and its top-level targets' names, capped: the outline as one line |
| **L2 signatures** | each child at L1 | the top-level targets at L2 (today's `sectionView` with nothing open) |
| **L3 declarations** | each child file at L2, subfolders at L1 | every line that is not a function body |
| **L4 full** | opened: each child at its own policy level | the text |

**As built (`foldProject`, `lib/src/fold_project.cpp`):** a folder at a level shows each child file one level lower and each child folder at names at most; a folder at
full shows its files at signatures and its folders at names (the policy default, since full must never pull a subtree's text in). A request on a folder (a path
ending in `/`, `apply` target, children or subtree) or on a file sets that node; the nearest request wins and a later one beats an earlier. An ancestor of any
request is raised to at least names, so the surface keeps the tree's shape.
A file something inside is asked for shows at least its signatures, so that what was asked opens within it.
A folder asked for by name (the root, or one a request names) lists each of its files, its subfolders still at their name lines; runs (11.3) are for the
folders passed through (owner, 2026-12-10). `FoldProjectPolicy` (data) sets the shortest run (3) and the most closed subfolder lines
a folder lists (64, the rest counted in one line).

Opening a folder opens **one level**: its files take their own levels, so a folder at L4 never pulls a subtree's text into the view. Every ancestor folder
of a shown file shows at least its L0 line, so the surface keeps the shape of the tree. A file header names its revision (`=== src/net/http.cpp r7 ===`).

### 11.2a The root: the project, a folder or a file as the anchor

A fold request names a **root**: the path whose subtree the canvas shows (`""` for the project, `src/net/` for a folder, `src/net/http.cpp` for a file). The
root is the top of the one view; everything is addressed under it and its ancestors show their name line (11.2). Levels are then set per region with the
requests of 4.4, so one request says what the owner asked for: an agent working on a module asks for the project with `core/` and `net/` at declarations
(no function bodies), the module's own files at full, and every other folder at names; any file under the root can be unfolded by a later request. A file root
is today's single-file view; a folder root is the same walk over less. The viewer reaches it through the Root choice of its code pane (11.1).

### 11.3 Runs: the files in between

A **run** is a maximal sequence of consecutive siblings in one folder (11.5's order), all at L0, none named by the task or a request, in a folder not asked
for by name (11.2). It renders as one line:
`… 37 files: a.cpp .. z.cpp (src/util/)`. A folder all of whose children would be one run shows as its own L0 line instead. A run never crosses a folder (so
it has one address and its counts come from one folder). It is the merge step of 4.5 ("adjacent L0 siblings merge into their parent's L0") made addressable:
derived by the view, never stored, never a block or an identity. Expanding a run lists its members at L0, paged as `tree` is.

Folder, file header, and run rows have no editable source coordinates. Any contiguous edit addresses one file and its file-local range. A request across
files is refused whole with the file or folder bound named.

### 11.4 Addressing: names and line numbers are per file

* **Addresses carry the path:** `src/net/http.cpp` a file, `src/net/` a folder (trailing slash), `src/net/http.cpp#app.core` or `#Parser::term` a target in a
  file (the claim form, `claims.hpp:39`), `src/util/[a.cpp..z.cpp]` a run, `=== READ: path LINES a-b ===` lines. The request forms already name a path.
* **Line numbers are the file's**, at every level, under each file header. The surface never numbers itself as a whole: a global number would move whenever an
  earlier file changed, while transactions, revisions, claims and rebases are all per file (`canvas.hpp:28-34`).
* **A bare name** (`startLoop`) resolves within the files shown open; if it matches in two, it is refused naming both `path#name` (R-FOLD-7 across files).
* **The base is per file:** the view records the revision of every file it shows or names (a `Pin` with one override per file, as `pinAtTip` writes it), so an
  edit to any of them names the revision it was shown, and a file shown only by name is still pinned.
* **An edit by lines to a file the agent saw only folded** is refused naming the file ("READ it first"); a `SYMBOL` edit to a target named in the view is
  allowed (owner choice 4).

### 11.5 Order and determinism

One total order: depth first; in each folder subfolders first, then files; names compared byte by byte. It is the order `tree` already pages in
(`query.cpp:343-375`), so the viewer's tree and the flattened view agree. `Canvas::paths()` is plain string order (`a.txt` sorts before `a/b.cpp`) and differs:
the surface uses the tree order, and a test pins it. Given the same tree at the pin, texts, outlines, annotations, policy, requests and budget, the bytes are
identical (R-FOLD-9): no clock, no file-system order, no hash order.

### 11.6 Budget and cost proportional to the answer

* **What is touched:** the ancestors of each open target (`folder()` costs the path's depth, `query.hpp:107`), the siblings listed or counted, and the texts
  of files shown at L1 or above. A file at L0 needs no text; a whole-folder run needs no visit below it (`filesBelow` is kept). A run inside a folder costs the
  entries it spans; past a policy cap (as `maxScan`, `query.hpp:59`) it says `≥ n files`. Nothing walks the repository (R-SCALE-1, R-AUTH-1).
* **The picker** is 4.5's with folder, file and run targets: open files keep at least their policy level; other files' floor is L0; the distance in the tree
  from the open set enters the ordering key, so far folders give up detail first and the open files' neighbours last.
* **Outlines** for files at L1 and above come from the per-content-id cache (R-SCALE-6, partly built), so a file unchanged across turns is not re-parsed.
* **Large repositories (profile B, 440,000 files, a third sidecars):** files the classifier marks binary, sidecar or generated (R-SCALE-5) never show above
  L0 unless asked and are counted in runs (`+147 .meta`), by a default policy rule, not code. A line-count total per folder (`linesBelow`) would need keeping
  as `filesBelow` is; until then a folder's L0 shows files only.

### 11.7 File summaries

One record shape (4.6), three sources:

| source | what | current when | default |
|---|---|---|---|
| **derived** | lines, language, the top-level names; the file's first doc comment, module docstring or first heading | always (computed from the shown text) | on |
| **authored** | a person's line: a `summary:` field on a file-level marker in the text, or a store record | in text: as the text is; as a record: while its anchor resolves | on when present |
| **model-written** | a store record with writer, model and the file's content id (`textId`) | only while the file's content id equals the recorded one; otherwise shown marked `summary r12` or dropped by policy | off unless the policy enables it (choice 11 of section 8) |

The file's content id is the anchor for a whole-file summary: staleness is exact and costs nothing to check. Folders get derived summaries only (counts and
child names); an authored folder summary is a store record anchored to the folder path (owner choice 6).

### 11.8 What F0 to F3 must keep, so this is not precluded

* **F0:** names resolve within one `(path, text)`; no region name is global across files (`path#region` stays the address); an ambiguity refusal returns its
  candidates as data, so the surface can prefix paths.
* **F1:** every fold record carries its `path` and the file's revision as well as `target, from, to, level, label`, even in a one-file view; the request
  footer names the path, never "the current file".
* **F2:** target kinds are an open set (folder, file and run are added above, never inside a provider); nothing about folders enters the outline layer.
* **F3:** `foldView(path, text, spec)` takes levels keyed by path-qualified names; **the file itself is a target** (L0 and L1 are its header and outline
  line); the cost of a file at each level is exposed, pure, so a cross-file picker can call it per file; line numbers stay per file. With these, F8 calls
  `foldView` per open file unchanged.

### 11.9 Recommendation: later, as F8 after F4; the four constraints of 11.8 now

Later, because what a folded file shows is F3's levels and how much fits is F4's picker: built before them, the surface would carry its own budget that F4
replaces. Nor is it on the critical path: Sub0Squad's many-writer plan puts one document per directive (`design-first.md` 3.8), and its K3 leaves file items
unchanged, so multi-file canvas workflows arrive after M1. The constraints of 11.8 cost nothing in F0 to F3 and keep F8 additive.

**F8:** `surfaceView(source, pin, spec)` over `DocumentSource` (section 13.1: `read`, `list`, and `children` added to the seam in this slice), with a
cached outline per content id; a `Canvas` with a `Pin` and a `QueryDocument` are read through adapters to that one seam, not through an interface of their own. Tests, written
first and seen failing: `test_outline` `surface-view-runs-and-addresses` (3 folders, 12 files; two files open in different folders show at their levels under
headers with per-file numbers; the rest collapse to one run per folder; a READ of a run lists it; `READ path#name` in a folded file opens it; a bare name in
two files is refused naming both; the same bytes twice) and `surface-view-deterministic-order` (`a.txt` and `a/` in the tree order, unlike `paths()`); metric
`surface-view-cost-proportional` (10^5 files in 10^3 folders: `visited` grows with the open files and their depth, not with the file count). Switch: none in
Canvas; Sub0Squad behind `SUB0SQUAD_FOLDS=surface`; the viewer as a view definition (backlog item 1).

### 11.10 Workspaces and repository mounts

A workspace view can show several repositories from one or more workspace roots as a single ordered document. Each workspace root and repository mount
is a derived fold target above folders. A named project may group mounts if the caller supplies that grouping. The initial design needs one grouping
level and independent mount pins. The existing `Workspace` continues to own sessions over its Canvas and Store.

* **Composition and addressing.** A workspace manifest fixes membership and order. Each mount has an opaque workspace-local ID, a repository identity and
  an independent resolved revision. Display names, checkout locations and requested refs are separate fields. Address a source location with workspace ID, mount ID,
  repository-relative path and a file-local target or range. `CMakeLists.txt` in two repositories has two addresses. In a single-repository view, the
  existing path shorthand is resolved within that repository. Refuse a cross-mount ambiguity with qualified candidates.
* **One model for both presentations.** Keep ordered target IDs, parent IDs, levels, diagnostics and source coordinates in structured rows. The flat
  text view renders those rows in depth-first order. The tree projects their parentage and selection. Both make the same requests and resolve the same
  pinned source. Derived rows carry no editable source coordinates. Read, edit, overlay and claim routing use the mount-qualified source location;
  a later edit still applies to one authorized file at one revision.
* **Dependencies are links.** A declared package records its source span and requested ref. Configuration evidence can attach an observed package
  source and a resolved repository target. A shared dependency may have several inbound links. Cycles are navigable without expanding the same mount
  recursively. An unconfigured, unavailable or unauthorized target cannot reveal names, counts or paths outside the allowed view.
* **Bounded reads.** Compose above `DocumentSource` and use each adapter's bounded children operation. Opening a workspace or mount lists its immediate
  children before reading any file bodies. An adapter that lacks bounded children must surface that limitation. Counts and diagnostics obey the same
  visibility scope as source reads. A commit pin covers committed content. A dirty worktree needs a captured snapshot to be reproducible.

The [headless workspace fixture and Squad run](GIT_SOURCE.md#repeatable-headless-workspace-check) exercise the row boundary. The
[F8 workspace surface](sessions/folding/08-workspace-surface.md) uses F4's shared budget and its single-repository folding rules. Revisions,
histories and write boundaries remain per repository.

### 11.11 Owner choices (default in bold)

| # | choice | default | alternative |
|---|---|---|---|
| 1 | when | **later, F8 after F4; 11.8's constraints now** | now, over today's per-file views and a separate budget |
| 2 | order | **the tree order (folders first, byte-wise names)** | the task's files first; plain path order |
| 3 | opening a folder | **one level** | the whole subtree |
| 4 | a line edit to a file shown only folded | **refused, "READ it first"; a SYMBOL edit to a named target allowed** | allowed |
| 5 | binary, sidecar and generated files | **counted in runs, never named above L0 unless asked** | hidden entirely |
| 6 | folder summaries | **derived; authored as a store record** | a folder README's first line |
| 7 | runs across folders | **no: a run is within one folder** | across folders |

## 12. Folding as a module: where it stands and what to clean up (assessed 2026-12-02)

**Can it be iterated on its own today? Only in part.** Per-test runs work (`ctest -R test_outline`), and the area gate selects by module. But folding has no
module: the fold code sits in `replies` (`outline.cpp`, beside edits, the canvas and turn control), so a fold change selects all of `replies`' tests and its
users; the marker reader sits in `blocks`, which has **no tests of its own**; the only benchmark row is `foldRegions` (none for the marker reader or the region
view); and no command renders a view, so trying a syntax or a level means writing a test.

What is tangled:

| what | where | problem |
|---|---|---|
| fold regions, three view renderers, read requests and answers, skeletons, language by suffix | `outline.cpp` (411 lines) | five jobs in one file; skeletons are not folding |
| providers, language detection, marker reader | `blocks.cpp` (715 lines) | the marker reader is a separate thing, shared with claims |
| region and block tests in one program | `test_outline.cpp`, linked as `replies` | `blocks` is only tested through a module above it |
| elided diff rendering | `view.cpp` (`elidedText`) | a second `...` format beside the fold line |
| "name matches" logic | `answerRead`, `sectionView`, `regionView` | three rules for opening by name |
| `bool python` | the older fold calls | the language is already derivable from the path |

**Plan, before F1 adds more.** Each step keeps output byte-identical unless said, and removes what it replaces.

| step | what | proof |
|---|---|---|
| M1 | `markers.cpp` / `markers.hpp` out of `blocks.cpp`, still in module `blocks`; `test_blocks` takes the outline, language and marker cases | existing cases pass unchanged; `blocks` has its own tests. **Done 2026-12-02:** consumers include `sub0canvas/markers.hpp` for `nestInMarkerRegions`; shared test helpers are in `lib/tests/outline_cases.hpp` |
| M2 | a module **`folding`** (`DEPENDS blocks support source layers`, section 13.1; `source` a new header-only module holding `source.hpp` and `MemorySource`): fold regions, the views, read requests and answers; `test_folding`; bench rows `foldRegions` (moved), `marker read`, `region view` | module boundary check; `ctest -L area:folding`; timing rows recorded on a quiet machine. **Done 2026-12-02:** skeletons are `skeleton.hpp` in `replies`, `MemorySource` is `memory_source.hpp`, `test_outline` is `test_folding`, the three bench rows are in place. Not yet: their baselines (a quiet machine), and the synthetic source stays in the bench until F3's `fold-view-same-bytes-any-source` needs it |
| M3 | F1 in that module: a view is computed as data, then rendered by one renderer; one name resolver for views and reads; `elidedText` uses the renderer | `fold-view-structured-matches-text`; the three views' output unchanged on a corpus dump. **Done.** The three presets produced identical bytes over 117 files. Ambiguous names now produce a diagnostic in the section view and READ, with region-qualified addresses where available. |
| M4 | a command to render a view from a file (`sub0canvas fold <file> [--open name]`), read through a new `FileSystemSource` in `app/` (13.1), the bench-side tool for syntax and level trials (F7) | `test_filesystem_source` checks scope and read status; `test_fold_cli` exercises the command on a file with spaces in its name. |
| then | F2, F3 (one `foldView` over a list of files), after which `foldedView`, `sectionView`, `regionView` and the `bool python` calls go once Sub0Squad has moved | section 11.0 |

Skeletons (`expandSkeleton`) stay in `replies`. **Maintenance to plan in:** Sub0Squad builds against this checkout and calls `foldRegions`, `sectionView`,
`answerRead`, the marker reader (its `canvas_agent.cpp`, `fork.cpp`, `shared_page.cpp`), so M1 and M2 keep the public headers' names until
it has moved, and each step is checked against its suite.

## 13. Where the text comes from, and layers in a view

The owner's words (2026-12-02, verbatim):

> Folding should have the source as a plug able interface, be it from a git repo, file system, mocked synthetic project, in memory project files etc. We also
> need to consider from the plan as to the fact the canvas is a layered system and we've considered the folding of the source code layer but it could apply to
> all/any layers and we may desire to have hybrid views so that for example a compile-error layer could be active over the code which wouldeam that errors would
> be injected into the textual canvas view for the code that is unfolded in the current view.

Read as: folding never reads files itself, it reads through one source seam with several implementations; the code is one layer among others, and any layer's
records fold with the same levels; a view can be **hybrid**: the code layer with one or more other layers active over it, their records written inline beside the
lines that are shown. Both stay views: nothing here writes to the document (R-BLK-12, R-FOLD-1).

### 13.1 The source seam: reuse `DocumentSource`

**What exists (verified at `44358e4`).** Text reaches code in the library through five shapes, each made for one caller:

| shape | for | where |
|---|---|---|
| `DocumentSource`: `read` (batched `(revision, path)` texts), `list` (paths under a scope), `resolve`, `history`, `changes`; a missing object is `unknown`, never an error | revision history, the resolver | `source.hpp:105-127`, module `git` |
| `TextSource::text(path, textId)` | the block index reading old text back | `block_index.hpp:53-60` |
| `ScratchLayer::BaseText` (a `std::function`) and `textAtPin(canvas, pin, path)` | a view's pending edits over its pin | `view.hpp:52`, `:219` |
| `QueryDocument::folder` / `text(textId)` | the query layer's tree and texts | `query.hpp:92-125` |
| plain `(path, text)` arguments | every folded view today: `foldedView`, `sectionView`, `regionView`, `answerRead` | `outline.hpp:35-52` |

Implementations of `DocumentSource` today:

| kind | implementation | state |
|---|---|---|
| git repository | `GitSource` (CLI or libgit2) | built, in `app/` (`app/git_source.hpp:31`); captured-output twin `FixtureSource` for tests (`lib/tests/fixture_source.hpp:64`) |
| in-memory project | `CanvasSource` over a `Canvas` and its steps | **test-side only** (`lib/tests/fixture_source.hpp:190`); no plain map-of-texts source exists |
| synthetic project | `StreamSource` over the seeded bench corpus and its edit stream | **bench-side only** (`bench/bench_history.cpp:32`) |
| file system (a working tree, uncommitted state) | `FileSystemSource` | Reads a live directory at the `worktree` revision; exposed by `sub0canvas fold`. |

**Decision (default):** folding reads through `DocumentSource` and no new interface: `read` for texts, `list` for what a scope holds, `resolve` for a revision
name. A view is given a source and a revision per path (the `Pin` shape: a canvas revisions per file, git per commit; ids are opaque, R-SRC-5). The plain-text
arguments go when the views become presets of `foldView` (F3, section 11.0): a caller holding texts in memory wraps them in the in-memory source, one line.

Where `DocumentSource` falls short for folding, and what each slice does about it:

| shortfall | effect | fix, in the slice that needs it |
|---|---|---|
| it lives in module `git` beside `git_plumbing.cpp` | a folding module depending on it would link git parsing | M2: `source.hpp` moves to a header-only module **`source`** (no dependencies); `git` depends on it. A move, not a copy |
| `history` and `changes` are required | a file-system or in-memory source has one revision | such a source answers `history` with its one revision and `changes` with nullopt (unknown, A20): honest under the contract, no split interface |
| no plain in-memory source | tests and Sub0Squad would each write one | M2: `MemorySource` (a borrowed `map<path, text>` at one revision id) in `source`, header-only; `CanvasSource` stays the history-shaped test adapter |
| no file-system source | `sub0canvas fold <file>` (M4) and a worktree view have nothing to read through | M4: `FileSystemSource` in `app/` (I/O stays out of the library): revision id `worktree`, `list` sorted byte-wise, an unreadable path `unknown`, a directory `absent` |
| `list` returns the whole subtree, there is no "children of a folder" | a surface view (F8) would cost the subtree, against R-FOLD-19 | F8: `children(revision, folder)` joins the seam with a default over `list`; `GitSource::children` (`app/git_source.hpp:38`) already answers it outside the seam |
| `FileText` carries no content id | the outline cache (R-SCALE-6) and summary staleness (11.7) need one | computed from the text read (`BlockIndex::textId`); a source that knows it (a git blob id) may add it later, as an optional field |
| no overlay of pending edits | a session's own edits are not in any source | not folding's concern: the session wraps its source so `read` returns the overlay where one is pending (one adapter over `ScratchLayer`), when a session view needs folds |

The synthetic source moves from the bench to test support in M2 (a seeded `DocumentSource` over `bench::Corpus`), so the folding bench rows and a
`fold-view-same-bytes-any-source` test can run over git captures, memory and synthetic texts alike.

**What the folding module may depend on:** `blocks` (outlines, the marker reader), `support`, `source` (the interface and `MemorySource`, header-only) and
`layers` (`LayerItem`, `Anchor`, `LayerMeta`: data, depends on `support` only). **Not** `identity`, `store`, `review`, `document`, `git` or `replies`: resolving a
block id or a `SourceAnchor` to a line at the shown revision is the caller's job (the block index, the resolver), done before the view is asked. `document` and
`review` sit above folding and call it.

### 13.2 Layers in a view

**What exists.** A layer is a list of `LayerItem` (`layer.hpp:26-35`): a key, a number, a kind, a title, a detail and one or more anchors, each a block id or a
path and line, with column and range (`layer.hpp:12-21`). Rendering for a model is in `document`: `layerSummary` (one line per item), `layerDetail`,
`layerInline` (the first few in full, under a character cap) and `layerFocus` (`doc_layers.hpp:77-87`, `layer_text.cpp:224-333`). Sub0Squad shows compile
errors and failing tests **beside** the code, not in it: the verdict carries the summary and the first few items in full (`canvas_agent.cpp:482-488`), and
the code view learns of them only through a text round trip: `layerFocus` writes `path:line` lines (`layer_text.cpp:325-333`) that the squad's `draftView`
parses back with a regular expression into `foldedView`'s focus lines (Sub0Squad `src/agent_card.cpp:54-58`), so the functions holding issues stay open. Nothing
writes a record into the view's text. Measured there: showing three issues in full by default regressed three of four cases; showing the layer only where the
gate's text clipped regressed none (LAYERED_DOCUMENT.md, "Measured in Sub0Squad").

**Any layer folds with the same levels.** A layer is a target, and each of its items is a target inside it:

| level | a layer | an item |
|---|---|---|
| L0 line | `issues 7 (5 error, 2 test)` | counted on its parent's line |
| L1 names | L0 plus the items' titles, capped (`+3 more`) | `I3 error: use of undeclared identifier 'pos'` |
| L2 signatures | each item at L1 plus where it is (today's `layerSummary` line) | L1 plus `in Parser::term (lines 17-26)` |
| L3 declarations | each item at L2, the first few at L3 (today's `layerInline`) | the producer's detail (`layerDetail` without code) |
| L4 full | every item at L3 | L3 plus the anchored lines |

So `layerSummary`, `layerInline` and `layerDetail` become presets of the layer at L2, L3 and per item, rendered by the one renderer (M3) and picked under the one
budget (F4); the three functions go once Sub0Squad has moved (section 11.0's rule). A layer is shown on its own (the prose layer above the code,
LAYERED_DOCUMENT.md), or as an overlay.

**Hybrid views: overlays inline.** A view spec names its base layer (the code) and an ordered list of **active overlays** (`issues` first). For each shown file:

1. **Placement by anchor.** The caller resolves every anchor to a line of the shown revision before the call (a block id through the block index, a
   `SourceAnchor` through the resolver) and passes the outcome: exact, moved (a suspect or re-anchored place, with its old line) or not placed. The view
   writes each placed record **below** its anchored line (a compiler's caret sits below the line too); a range anchor sits below its first line and names its end
   (`21-23`). A record with several anchors is written in full at the first shown anchor and as a back reference (`I3 again`) at the others.
2. **Inside a fold.** A record whose line is in a folded range is not written; it is **counted on the fold line** (`... (14 lines folded: 3-16; factor;
   issues: I2)`), capped (`I2 I5 +3`). Whether it opens the fold is **policy, not code**: the built-in default policy has the rule `{match: holds an active
   record of kind error, level: L4, floor: L1, priority: high}` for the innermost function holding it. The budget may still fold it to its floor, and then it is
   counted. This replaces the `layerFocus` text round trip with data.
3. **Several layers.** Records on one line are ordered by the spec's layer order (default: issues, review, prose, annotation), then kind (error, warning, test,
   note), then column, then key; at most `perLine` (default 3) are written, the rest counted (`+2 more`). Each layer has a one-letter prefix for its record
   addresses (`I`, `R`, `P`, `A`): `I3` is item 3 of `issues` as it stands (the number `=== READ: ISSUE 3 ===` already uses).
4. **Stale after edits.** A record is written only at a line it resolves to **exactly** at the shown revision. A moved record is written with `?` and its old
   place (`r5 line 22`). A record whose anchor does not resolve (its block edited past recognition, its file not in the view, an orphan) is never placed at a
   guessed line: it is listed in the file's footer with its revision (`~ R2 r3 line 40`). Re-deriving a layer (the issues of a new verdict) replaces its records;
   the view never mixes records of two derivations of one layer.
5. **Kept apart from the source.** Every row the view derives (a fold line, an overlay row, a footer, the request line) has **no number column** and starts with
   six spaces and a sigil (`...`, `!` exact, `?` moved, `~` stale), never a digit then `|`. Line numbers are the file's and skip nothing for overlay rows. The view
   returns these rows as data with their kind (F1). Today one copied derived row defeats the number-column stripper, which strips only when **every** non-blank
   line has the column (`canvas.cpp:236-255`), so the numbers and the row would both land in the file: the reply readers (`parseCanvasReply`, `applyEdits`,
   the view-echo check `turn_control.cpp:166`) therefore drop any line that is an exact copy of a row this view rendered, before the number-column rule, and
   report it (R-EDIT-4 counts it).
6. **Budget and determinism.** Overlay rows are part of a target's cost at a level, so the picker (4.5) sees them; the overlays together get a share of the budget
   (default a quarter); past it, records demote to counts in the order `(kind, distance from focus, layer order, key)`. Same inputs (texts, records and their
   placements, spec, budget) give the same bytes (R-FOLD-9). Overlays are **off unless the spec names them**, because of the measurement above.

The view accepts ordered `FoldOverlay` groups whose anchors have already been resolved by the caller. It emits overlay rows and footers,
and exposes record counts on each fold. A repeated anchor produces a back reference after the first visible occurrence. For agent replies,
collect the rendered derived lines with `collectFoldEchoes` and pass that set to the reply parser and the streaming check.
The edit appliers report the removal count. A section that would become empty when its only contents are copied rows is refused.
The policy rule for opening error targets and the overlay share belong to the shared budget work.

**Worked example.** `calc.cpp` at revision 7, the `issues` layer of this turn's verdict and a `review` layer written at revision 5 active over it, a budget that
keeps one of the two functions holding an error open:

```
=== calc.cpp r7  overlays: issues (r7), review (r5) ===
   1| #include "calc.hpp"
   2| #include <cmath>
      ... (14 lines folded: 3-16; factor; issues: I2)
  17| double Parser::term()
  18| {
  19|     double v = factor();
  20|     while (peek() == '*' || peek() == '/') {
  21|         char op = src[pos++];
      ! I1 error 21:23 use of undeclared identifier 'pos'
  22|         double r = factor();
  23|         v = op == '*' ? v * r : v / r;
      ? R1 review (r5 line 22): division by zero is not checked
  24|     }
  25|     return v;
  26| }
      ... (30 lines folded: 27-56; expr, parse)
      ~ not placed: I3 calc.hpp:12 (file not in view); R2 r3 line 40 (its block changed since)
=== READ: calc.cpp SYMBOL factor ===    === READ: ISSUE 2 ===    MORE I1
```

`term` is open because it holds `I1` (the policy rule); `factor` holds `I2` too but the budget folded it to its floor, so `I2` is counted on its line;
`R1` moved one line since revision 5 and says so; `R2` and `I3` are listed, not placed. A worker that copies lines 21 to 23 with the `!` and `?` rows into a
`LINES 21-23` edit gets those two rows removed and a note, and the number column stripped.

### 13.3 What this changes in the slice order

F0 is done. M1 to M4 stay first, with two amendments; F1 and F3 gain parts; two slices are new. Each: test written first and seen failing.

| slice | change | test | switch |
|---|---|---|---|
| **M2** (amended) | module `source` (header-only: `source.hpp`, `MemorySource`); `git` depends on it; `folding` is `DEPENDS blocks support source layers`; the seeded synthetic source moves to test support | `check_modules` and the closure program; `test_folding` `memory-source-reads-and-lists` | none |
| **M4** (amended) | `FileSystemSource` in `app/`; `sub0canvas fold` reads through it | `app` test `fs-source-list-read-deterministic` (sorted listing, unreadable is unknown) and the fold command on a fixture | none |
| **F1** (amended) | the data holds every derived row with its kind (fold, overlay, footer, request), never numbered | `fold-view-structured-matches-text` | none |
| **F3** (amended) | Source-backed `foldView` and detail levels implemented. Converge the legacy presets and migrate their consumers with F4's shared budget, then remove the superseded entry points. | `test_folding`, `test_git_source` (memory, worktree, Git CLI, libgit2). Exercise the Canvas source as part of the consumer migration. | none in Canvas |
| **O1** (new, after F3, before F4) | overlays inline: placement, counts on fold lines, layer order, stale and moved records, derived rows refused as text by the reply readers; the error-opens-its-function policy rule replaces `layerFocus` as focus when F4 adds the policy and floors | `test_folding` `overlay-inline-placement-and-order`, `overlay-in-fold-counted`, `overlay-stale-record-not-placed`; `test_edits` `overlay-row-never-written` | Sub0Squad `SUB0SQUAD_OVERLAY=issues` (off by default; paired-seed arm against today's verdict text) |
| **F4** (amended) | overlay rows in the cost; the overlay share | `fold-budget-deterministic` with overlays | none |
| **O2** (new, after F4) | layer records as targets at the five levels; `layerSummary`, `layerInline`, `layerDetail` become presets, removed once Sub0Squad has moved | `test_doc_layers` `layer-fold-levels-superset` (each level holds the one below; the presets' output unchanged on the tier 0 verdicts) | none in Canvas |

Order: M1, M2, M3, M4, F2, F3, O1, F4, O2, F5, F6, F7, F8. O1 before F4 so the picker counts overlay rows from its first version; O2 after F4 because a layer
on its own needs the picker.

### 13.4 Owner choices (default in bold)

| # | choice | default | alternative |
|---|---|---|---|
| 1 | the source seam | **`DocumentSource` as it is, moved to a header-only module `source`** | a narrower `TreeSource` (read, list) with `DocumentSource` extending it |
| 2 | one-revision sources (file system, memory) | **one revision in `history`, `changes` unknown** | split history out of the interface |
| 3 | the file-system source's revision | **the fixed id `worktree`; content ids per file** | an id hashed from the listing and texts |
| 4 | overlays by default | **off; named in the spec; measured in the squad first** | the issues layer always on |
| 5 | where a record sits | **below its anchored line** | above it |
| 6 | a record inside a fold | **counted on the fold line; errors open their function by a policy rule under the budget** | always forced open, whatever the budget |
| 7 | a record that does not resolve exactly | **moved: written with `?` and its old place; stale or unplaced: footer only** | written at its old line, marked |
| 8 | a derived row copied into an edit | **an exact copy is removed and reported** | the edit is refused |
| 9 | overlay budget | **a quarter of the view's budget, then counts** | no separate share |
| 10 | order on one line | **layer order, then kind, column, key; three per line** | by the time a record was written |

## 14. Coherence pass: one rule per concept, edge cases, order (2026-12-03)

Reviewed by reading the code at `4d5921f`; nothing was run. Cases marked † are inferred and need their test to confirm them. Where this section and an earlier
one disagree, this one is the proposal and the earlier text is amended when its slice lands. The defaults of 14.4 are provisional until the owner says otherwise.

### 14.1 Nine concepts, one rule each

| concept | rule | where the code contradicts it today |
|---|---|---|
| source | a view reads `(path, revision)` through `DocumentSource`; every row, record and address carries both | `FoldRequest` has no revision; a request naming a path outside the view is dropped silently |
| target | one target tree per file (root, regions, containers, access sections, boilerplate, functions, declarations; plus line ranges), built by one function | four builders: `sectionView`, `answerRead`, `regionFoldView` and `planFile` see different target sets, two by `bool python` |
| address | what a view prints for a target resolves to that target alone at that revision | an unnamed function's fold prints `""`, which means the file; inline methods have no container name; overloads print as `f, f` |
| level | five ordered levels; a step up shows more, or is skipped | `names` and `signatures` render a function alike; the brace rule "keep first and last line" is applied to Python classes, headings and the file |
| request | `{address, expand or level, revision seen}`, relative to the level the target is shown at, never dropped silently | expanding the file returns it whole, which `answerRead` says never happens; a lower level is ignored without notice |
| policy | data rules `{match, level, floor, priority}`, the only source of levels beside requests | the code's default is `declarations`, the design's L1; three presets carry their own rules |
| budget | one picker over a pure cost per target and level, taken from the one renderer | `foldedView` estimates 60 per region; `FoldSpec` has no budget |
| row | source rows carry the number column, derived rows six spaces and a sigil; all are data, strings only at the edge | the string presets return no rows |
| echo | a reply line is an echo when it matches a derived row sent for that path in the session's window and is not in the file at the edit's base; echoes are removed and counted | matching is exact and ignores the file, so real source equal to a fold row is removed; **two number-column strippers**, `canvas.cpp` all or nothing, `edits.cpp` line by line (a Markdown line `1\|2` in a SEARCH loses `1\|`); a copied changed row keeps its `+` |

**Remove or rename as the slices allow:** `FoldRegion`, `foldRegions*`, `bool python` (one target tree); an `OutlineNode::closer` line in place of
`bodyTo` meaning two things; one `worthFolding()` for the several minimum-fold rules; `Hidden` into `FoldRecord`; the function `foldView` and the type `FoldView`
no longer sharing a name; `regionFoldView` once the command uses `foldView`; `answerRead` as an expand request through the one planner, with a line cap; one stripper.

### 14.2 Edge cases

| group | case: what it should do | test |
|---|---|---|
| addressing | overloads and repeated names: candidates printed as `f@12`, `f@30` | `ambiguous-candidates-addressable` |
| addressing | inline method: `Class::method` resolves | `inline-method-container-address` |
| addressing | unnamed target: addressed by its range | `fold-address-roundtrips` |
| addressing | renamed between turns: a notice; the caller may pass a rename map | `request-renamed-target-noticed` |
| addressing | line range asked against an older revision: refused with the current range, or mapped by caller hunks (today applied to the new text) | `request-stale-range-refused` |
| addressing | path not in the view: a notice | `request-unknown-path-reported` |
| addressing | `READ` of a path with spaces (today split on the space) | `read-path-with-spaces` |
| addressing | `READ SYMBOL`: exactly the target's span (today one line past) | `read-symbol-exact-span` |
| text | empty file: an `(empty file)` row | `empty-file-row` |
| text | CRLF: stripped by every view; a line edit keeps the file's ending | `crlf-every-preset`, `lines-edit-keeps-eol` |
| text | no final newline: a line edit does not add one | `lines-edit-keeps-missing-eol` |
| text | byte-order mark: skipped when scanning † | `bom-first-line-recognised` |
| text | not UTF-8: passed through with a notice | `non-utf8-noticed` |
| text | very long line: clipped as a derived continuation row | `long-line-clipped` |
| text | unbalanced brace mid-edit: fold the unparsed tail and name the line (today later functions are swallowed) | `unbalanced-tail-folded` |
| languages | `#if`/`#else` with two openers †; braces in multi-line raw strings † | `preproc-branches-partial`, `raw-string-braces-ignored` |
| languages | C++ signature over several lines; the `template<>` line inside the span | `cpp-multiline-signature`, `template-line-in-span` |
| languages | Python: multi-line `def`; nested `def` addressable; a column-0 string †; mixed indentation † | `python-multiline-signature-stays`, `python-nested-def-target`, `python-col0-string`, `python-mixed-indent-partial` |
| languages | HTML: `@media (...) {` is not a function †; Markdown headings nest by level | `html-inline-css-no-function`, `markdown-headings-nest` |
| levels | every level holds the one below; a step that adds nothing is skipped or said | `fold-levels-superset`, `more-always-changes-or-says` |
| levels | under three lines never folds, in every preset | `short-target-never-folds-any-preset` |
| levels | a range inside a folded function keeps the signature | `range-in-fold-keeps-signature` |
| overlays | a record on a file not shown goes to a stated "not placed" row, not the first file's footer | `overlay-unplaced-multi-file` |
| echo | real source equal to a fold row is kept | `echo-real-source-line-kept` |
| echo | a reindented echo, or one from an earlier turn, is removed | `echo-reindented-removed`, `echo-older-turn-removed` |
| echo | a copied changed row `12\|+x` yields `x` | `number-column-exact-format` |
| budget | the floor exceeds the budget: the view says by how much; ties broken by a total key | `fold-budget-deterministic` |
| many writers | another writer commits between view and request: say what changed since | `since-you-looked-notice` |
| many writers | another writer commits between view and line edit: the edit names its base; an overlap is refused | `lines-edit-stale-base-refused` |

Language cases are provider changes, each behind the byte-identical dump, or the tree-sitter provider's job.

### 14.3 Coherence before F4

The table records the coherence work before F4. The target tree is shared by the structured planner, legacy view presets and symbol reads. The renderer's
target and level cost is measured through `foldTargetCost`. The whole-file expand limit uses the rendered byte count. F4 will apply a shared budget across
targets and overlays, using the policy floors and priorities in 4.5.

Requests include the revision seen. A stale range is refused unless the caller passes a range mapped to the current revision. A bare READ path with spaces
can be quoted, and a path in a LINES or SYMBOL request can contain spaces without quoting. The four-view echo window in the Squad authoring loop uses the
rows emitted for the same file and preserves matching lines already in its base source.

| step | what | removes |
|---|---|---|
| C1 | the legacy preset opens every match again; addresses round-trip (ranges for unnamed, container names, `@line`) | the `""` target |
| C2 | one echo rule and one number-column stripper (it loses text today, so early) | `stripNumbers`, `stripNumberColumn` |
| C3 | one target tree for all four entry points | provider choice by `bool python` |
| C4 | the `closer` field | the `python ?` branches, the `READ SYMBOL` off-by-one |
| C5 | one minimum-fold rule; levels that add nothing skipped; `MORE` from the shown level; the missing level tests | the separate minimum rules |
| C6 | requests carry the revision seen; unknown-path and stale-range notices | silent drops |
| C7 | text shapes at the view boundary (BOM, CRLF, empty file, endings kept) | |
| C8 | `sub0canvas fold` on `foldView`; structured overlay rows; cost per target and level; the additive provider signature; the file source's Windows paths | `regionFoldView` |

Then F4, after which the presets go once Sub0Squad has moved, and O2, F5 to F8.

### 14.4 Choices (default in bold)

| # | choice | default | alternative |
|---|---|---|---|
| 1 | telling duplicates apart | **`name@line` at the shown revision** | `name#2` |
| 2 | address grammar | **`path#seg/seg`, the language's spelling accepted as an alias** | per-language separators |
| 3 | ambiguous names | **refused by `foldView`; the legacy preset opens every match until removed** | open every match everywhere |
| 4 | echo window | **the last four views of the path, a line kept when it is in the file** | the current view only |
| 5 | stale range | **refused showing the current range; mapped when hunks are passed** | applied as given |
| 6 | expanding a whole file | **within budget, else the outline and a notice** | always |
| 7 | long lines | **clipped at 1,000 characters** | never |
| 8 | not UTF-8 | **passed through with a notice** | refused |
| 9 | default level | **L1 outside the focus, as policy data** | `declarations` |
| 10 | "changed since you looked" | **shown when the revision seen differs** | off |
| 11 | Markdown headings | **nest by level** | flat |
| 12 | `closer` | **a new field** | redefine `bodyTo` |

### 14.5 A block reference (pasting a block into a chat)

Right-click a block (its row or a line of its source) in the viewer, the folding lab, the Qt viewer or the Python viewer and copy:

```
`lib/src/query.cpp#opTree` (lines 389-426, rev 79ae00012345)
```

`path#target` is an address of 14.4, so `sub0canvas fold lib/src/query.cpp declarations --fold 'lib/src/query.cpp#opTree' full` shows that block. The
target is the block's own address (`data/data`, `f@12`); where no address names it alone it is the line range. The revision is the one viewed, and is
left out when the files are working copies. `blockReference` (C++) and `src/block-reference.js` write the text, held together by
`fixtures/block-reference/vectors.tsv`. The viewer's documents carry no addresses, so there the target is the block's name when no other block of the
file has it, else the line range.

## 15. Hard and soft blocks: where an edit may not reach (owner, 2026-12-03)

The owner's words:

> in the special case of the file and folder block folds in the view that single contiguous edits cannot span those blocks, they are are a strict guard type block
> which functions, class etc can be written via the canvas and modified as such more freely. It's possible the single file virtual blocks could be assumed similar
> as to file blocks and be hard boundariy constraints when written inside. This ruling should enforce encapsulation of work and tree break limits.

| block | kind | rule |
|---|---|---|
| folder, file | **hard** (decided) | one contiguous edit stays inside one file. No edit form, and no content inside an edit, reaches across a file or folder block, including their fold lines and the run lines between files (11.3). Work on two files is two edits |
| region, namespace, class, function, access section, boilerplate | **soft** (decided) | written and rewritten through the canvas freely: an edit may add, remove, split or span them |
| virtual block inside one file | **hard when written inside** (provisional, below) | a writer working inside one has its bounds as the limit of each edit, as if it were a file |

**Refused whole, never clipped:** an edit that would cross a hard bound changes nothing and names the bound.

The `file-bound-holds-against-content` regression checks LINE, LINES, AFTER, SYMBOL, SEARCH and FILE. Framed FILE payloads keep apparent protocol lines
inside their named file. Cross-bound requests are refused with the bound named. F8 must preserve this property when the view includes folder and run rows.
The [F6 brief](sessions/folding/06-volatile-regions.md) carries the provisional virtual-region rule.

**The virtual case: left open, taken at the recommendation for now** (owner, 2026-12-03: "Leave this open, but at the recommendation for now"). Provisionally:
only store-record volatile regions are virtual blocks (in-text marker regions are not); a writer is bound by being assigned one or claiming it, not by a view that
opens it; a writer bound to none may span one. Build to this, in one place, so that changing it stays cheap.

## 16. Scratch blocks and creation records (owner, 2026-12-03)

The owner's words:

> be able to create a scratch block. So a virtual file/block region into which code could be written. So for pre-integration of a shared/module work for example
> that needs a place. Creation of such a block (or any for this matter) should have attached meta data about who/what/why so that when an integrator gets the
> scratch block in the projects view they can see what it was made to contain without reading the entire content so it can be decided how/where to copy/merge
> and so forth.

Required: R-FOLD-31 to 33. **Not built.** What follows below the owner's words is the proposed design, open to change.

**The block.** A named virtual file, or a region of one, whose text is held in the store and not in any source file. It is written, read, folded and claimed
through the canvas as any block is, and is shown in the project view marked as scratch. It stays out of the identity index, the working tree, builds and
exports. Unlike a volatile region (4.6), which ranges over existing text and goes with the run, a scratch block holds its own text and lasts until it is
integrated or discarded. It is a bound for the edits of a writer working inside it, as in section 15.

**The creation record.**

| field | holds | set by |
|---|---|---|
| who | the writer, and the work item when there is one | the harness, never the model |
| when | event order and the base revision it was created against | the harness |
| what | what the block is meant to contain: one line, and optionally the names it should provide | the creator; required for a scratch block |
| why | the purpose or request it serves | the creator; required for a scratch block |
| where | a suggested destination | the creator; optional, a hint only |
| state | open, ready, integrated (with where it went) or discarded | later events; creation is never rewritten |

**What an integrator sees** without opening the block: the record, its size and the outline of what it actually declares (derived, so always current), with a
name promised in `what` and not declared, or declared and not promised, marked. A `what` written before the content last changed is shown with its revision, as
a summary is (4.6). Opening, folding and detail levels then work as for any file.

**Integrating** is ordinary edits to the destination, of the whole block or of blocks inside it, followed by an event that records where they went. No single
edit spans scratch and destination (section 15).

A draft that should become a new source file needs an explicit create-if-absent materialization through the same typed CLI and tool operations. The
[write-tooling brief](sessions/write-tooling.md) carries the publication, retry and acceptance rules.

**Other blocks.** Who and when are recorded for every block creation the canvas sees. What and why are carried when given, as an annotation (4.6).

**Open, with the recommendation taken until the owner says otherwise:**

1. Must an ordinary block creation (a plain edit that adds a function) give what and why? **No:** requiring it would refuse normal edits.
2. Does a scratch block survive the run? **Yes:** pre-integration work may wait for its integrator.
3. May a scratch block be compiled or tested in place? **Not in the first slice.**

### Structure and rows in the Folding Lab

The Web lab can ask the fold planner for its language-neutral target hierarchy. The hierarchy comes from the same parse that produces the rows.
It includes provider provenance, parent scopes, source spans, and the addresses accepted by the planner. A file-level control changes the file's
detail. A fold row opens the hidden source span it represents. A gap between named targets belongs to the surrounding scope. It appears as **File content**
when that scope is the file. The gap can be unfolded on its own.

In the route sample, `treesitter-python@3` recognizes the module docstring and the following import run as separate fold targets. The `Route`
class owns `__init__`, `itinerary`, and `reverse`. `read_route` is a sibling of the class. The lab displays a single-line function or method signature
with its body fold when they are adjacent. It still sends the exact body range when the user selects **Unfold**.

**Short bodies and explicit summaries.** The structured planner's `autoExpandBodyLines` setting defaults to zero. Positive values
leave callable bodies with at most that many source lines visible. The count excludes the signature and a closing delimiter.
The lab omits `autoExpandBodyLines` when it is zero. An explicit `setFoldLevel` changes only its selected scope. Later requests can reopen the scope or its children.

**Visible-context shortcut.** Native clients can use the planner's existing `detail` request. From a container summary it reveals
the immediate child context. Repeated requests can expose declarations while leaving descendant bodies available as folds.
**Full unfold** uses `expand` to show the whole selected scope recursively. Both initial detail and subsequent actions are subject to the
[view budget](#45-the-budget-picks-levels-deterministically). A positional source-range action opens only its source range when it fits.
