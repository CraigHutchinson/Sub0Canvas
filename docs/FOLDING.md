# Folding: one model for what a view hides, how much it says about it, and how an agent asks for more

Status: design (2026-12-02). Nothing here is built except what section 2 reviews. Requirements: R-FOLD in [REQUIREMENTS.md](REQUIREMENTS.md). Order of work:
section 9 and [BACKLOG.md](BACKLOG.md). The views it generalises are in [CANVAS.md](CANVAS.md) ("Folded views and reads"); the outline it reads is
[BLOCK_DISCOVERY.md](BLOCK_DISCOVERY.md); who decides what is shown is BLOCK_DISCOVERY 4.7 and R-BLK-12.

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

| # | defect | where | test that should fail today |
|---|---|---|---|
| 1 | **Views and claims see different regions.** The view nests over the provider's outline, so a marker inside a function body is dropped (`insideBlock`); claims nest over an empty outline (`nestInMarkerRegions({}, before)`), so the same marker is a region there. One text, two region sets, depending on the caller (against R-BLK-11). | `outline.cpp:275`, `blocks.cpp:573-575,586`, `claims.cpp:539` | `region-set-same-for-every-caller` |
| 2 | **An unnamed `// #region` re-pairs the markers.** `// #region` with no name is not a begin (the begin test needs the trailing space, and trailing blanks are trimmed first), but its `// #endregion` is an end, so it closes the enclosing region early; the real end then closes nothing. | `blocks.cpp:584-585,595-602` | `region-unnamed-marker-keeps-pairing` |
| 3 | **`// #endregion name` is not checked** against the region it closes: mismatched nesting is accepted silently. | `blocks.cpp:585,597-602` | `region-endregion-name-mismatch-partial` |
| 4 | **Only `// #region` is a marker.** `//#region` (VS Code's own TypeScript and JavaScript form), Python `# region` / `#region`, C# `#region`, C++ `#pragma region`, `<!-- #region -->`, `/* #region */` are not read, so Python, C#, HTML and CSS files have no regions, in views or claims, and nothing reports it. | `blocks.cpp:585` | `region-markers-per-comment-style` |
| 5 | **Opening by qualified name never works.** `named` compares the leaf `n.name` (braces set it to the leaf, `blocks.cpp:294`) with the request, then the leaf of the leaf: `Parser::term` matches nothing. The K0 brief's `app.core.startLoop` (region-qualified) is not supported either. `sectionView` accepts qualified names, so the two views disagree. | `outline.cpp:236-239` | `region-view-opens-qualified-name` |
| 6 | **Names are ambiguous and nothing says so.** A bare name opens every function of that name in every region and any region of that name (a function and a region sharing a name both open); two regions with one name are both opened, and a claim on `path#name` covers both. | `outline.cpp:238`, `claims.cpp:546` | `region-duplicate-name-reported` |
| 7 | **Two nesting rules.** Claims nest by dotted prefix (`app.games` holds `app.games.racer` wherever it is written); the view nests by position. A region `app.games.racer` written outside `app.games` is covered by a claim on `app.games` but not opened with it. | `claims.cpp:183-188`, `blocks.cpp:607-610` | `region-nesting-dotted-agrees-with-position` |
| 8 | **Folds that save nothing.** A one-line body becomes a one-line fold marker, longer than the line it hides; the test pins it (`(1 lines folded: 7-7; stopLoop)`). An empty region (its two marker lines) folds to one line. R-VIEW-2 says bodies of one or two lines never fold. Also "1 lines". | `outline.cpp:259,265,283`; `test_outline.cpp:294` | `region-view-never-folds-short-bodies` |
| 9 | **Python bodies lose their last line.** The view hides `bodyFrom..bodyTo-1` for every language; for `indent@2` `bodyTo` is the last body line, which must be hidden too. Latent until defect 4 lets Python have regions. | `outline.cpp:259` | `region-view-python-folds-whole-body` |
| 10 | **`partial` is dropped.** An unbalanced, mismatched or cut marker makes the outline partial, and the view shows the file as if nothing were wrong (a region whose end sits inside a function is silently not a region). Separately, `nestInMarkerRegions` drops a node a region boundary cuts (`if (!placeInRegion(...)) partial = true`), so it is neither listed nor openable; unreachable from the view today, reachable for any outline whose nodes overlap markers. | `outline.cpp:275-289`, `blocks.cpp:610-612` | `region-view-reports-partial` |
| 11 | **Markers in comments and strings count.** A `// #region` line inside a `/* */` comment or a multi-line string is a marker (R-BLK-5 not met for markers; BLOCK_DISCOVERY 4.7 records it). | `blocks.cpp:578-586` | `region-marker-in-comment-or-string-ignored` |
| 12 | **The name is the whole rest of the line.** `// #region app.core loop and timers` names the region `app.core loop and timers`, so claims by dotted name and opening by name break as soon as an author adds a description (the usual editor convention is free text after the marker). Trailing tabs stay in the name (only blanks and CR are trimmed). | `blocks.cpp:584,590` | `region-name-first-word-rest-description` |
| 13 | **The fold label is unbounded and flat.** A folded region lists every function name of every nested region in one line, with no cap and without the nested regions' own names; an unnamed function folds with an empty label (`; )`). | `outline.cpp:246-252,259,265` | `region-label-capped-and-nested` |
| 14 | **A region cannot be read by name.** `answerRead` resolves `SYMBOL` over `foldRegions` (functions only), so `=== READ: a.js SYMBOL app.core ===` answers "no function named"; and `regionView` has no footer saying how to ask (`foldedView` has one, `outline.cpp:219`). | `outline.cpp:219,329` | `read-symbol-opens-region` |
| 15 | **CRLF leaks.** Lines keep their CR (`scan::splitViews` keeps it), so view rows end `\r\n` while fold rows end `\n`. Shared with the other views. | `outline.cpp:287` | `region-view-crlf-rows` |
| 16 | **The fold line is a contract nobody owns.** Sub0Squad's `compactFolds` parses it with a regex and replaces it with `... B5 ...`, dropping the label: in its compact modes region names and their function lists vanish. A change of wording here silently breaks it. | Sub0Squad `src/canvas_agent.cpp:145-152` | `fold-view-structured-matches-text` (here); the squad's `compact-folds-keep-label` |

Worst, in order: 1 (two region sets), 2 and 3 (silent re-pairing, which moves claim boundaries), 5 and 6 (cannot name what to open), 4 (most languages
have no regions), 8 (contradicts R-VIEW-2).

**As fixed (2026-12-02, slice F0):** defects 1 to 6, 8 to 14 are fixed and tested (`test_outline`, `test_claims`). Left: 7 in part (a region written outside the
one its dotted name puts it in is now reported; claims still nest by name), 15 for the older views, 16 (folds as data, slice F1). Known limits of the marker
reader: a `/*` inside a script regular expression opens a comment to it, and multi-line strings of languages other than script and Python are not followed.

## 3. What the outline providers can supply today (verified in `lib/src/blocks.cpp`)

| fact a summary needs | `braces@4` (C-like) | `indent@2` (Python) | `markdown@1` | marker regions |
|---|---|---|---|---|
| functions and methods | yes, flat; `kind` is always `function` (`:292`) | `def` / `async def` only (`:372`), flat | no | as children |
| classes, structs, namespaces, enums, modules | **no**: an opener with no `(` is not a node, only depth (`:331`) | **no**: `class` is skipped | no | n/a |
| members' owner | only when the source qualifies (`Parser::term` out of class); a method in its class is unqualified | no | no | the innermost region |
| signature | the name line only, whitespace collapsed (`:300`): a multi-line parameter list is cut | the `def` line only | the heading line | the marker line |
| declarations without a body (prototypes, fields, `using`, typedefs) | **no**: a header of declarations has no nodes | no | n/a | n/a |
| public / private | **no** (access labels are not read) | by name only (`_x`), derivable, not emitted | n/a | n/a |
| types of parameters and returns | inside the signature text only | inside the signature text only | n/a | n/a |
| doc comments | **no** (R-BLK-6 is Python decorators only) | no (docstrings not read) | n/a | n/a |
| nesting | none (children empty) | none | none (headings flat) | yes, nested as written |
| boilerplate ranges (licence header, includes, imports) | no | no | no | no |

So today a fold can list a region's **function names** and show **signature lines**; it cannot list a class's public members or its types, cannot fold a
class or namespace as a unit, and cannot tell boilerplate. Those need container nodes and access sections from the providers (slice F2), which change the
outline and so must leave identities unchanged (the identity policy selects function-like nodes; R-BLK-10, R-BLK-11).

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

| level | shows | region, namespace, class | function | access section, boilerplate |
|---|---|---|---|---|
| **L0 line** | one elision line: kind, name, range, line count | `region app.core 2-9` | `startLoop 3-5` | `private 12-13`, `includes 1-4` |
| **L1 names** | L0 plus the names of the direct children, capped (`+12 more`), types first, then functions; public only when the policy says so | `region core.math: Vec3, Quat; dot, cross` | the signature line, body elided (today's fold) | the member names |
| **L2 signatures** | the real signature lines of the children, numbered, each child at L1; nested containers at L1 | the class line, each member signature, the closing line | L1 plus its doc comment | each declaration line |
| **L3 declarations** | every line that is not a function body: fields, types, comments, signatures (today's `sectionView` inside the target) | all of it but bodies | L2 plus nested functions' signatures (lambdas, local `def`) | whole |
| **L4 full** | the lines as they are | whole | whole | whole |

A level that adds nothing for a kind (L3 of a short function) renders as the next higher one. A fold that would hide fewer than three lines is not made:
the lines show (R-VIEW-2, R-FOLD-12). The existing views are presets: `foldedView` is "functions at L1, focus at L4, within a budget"; `sectionView` is
"named functions L4, the rest L1"; `regionView` is "named regions L4, other regions L1, functions inside an open-holding region L1". They stay as wrappers
(Sub0Squad calls them).

### 4.3 Default level policy

A policy is data: an ordered list of rules `{match, level, floor, priority}`, where `match` is a kind, a name pattern, a region path, a tag from an annotation,
or "the task's targets". `floor` is the lowest level the budget may push a target to; `priority` orders who gives up detail first. Precedence, highest first:

1. the agent's requests in this session (4.4);
2. the task: what the consumer passes (a plan item's region at L4, the regions it calls into at L2, the rest at L1);
3. annotations, store records before in-text markers (4.6);
4. the document's default policy (a store record or `.sub0canvas/config.json`, as identity granularity is, BLOCK_DISCOVERY 4.7);
5. the built-in default: regions and containers L1, functions L1, boilerplate L0, the focus L4.

The owner's example is a rule `{match: region core.math, level: L2, floor: L1, priority: high}`: the 3D game's maths always shows its signatures and never
drops below names.

### 4.4 Requests

Two requests, each naming a target by the name in its fold line (stable across reflow, unlike a per-view counter):

* **expand**: the target to L4 (today's `READ ... SYMBOL` / `LINES`, extended to every target kind: defect 14);
* **detail**: the target one level up, or to a named level (`names`, `signatures`, `declarations`).

A request for a target not in the view, or an ambiguous name, gets a short message naming the candidates (R-FOLD-7, R-FOLD-8). A third, **collapse**, is
an owner choice (section 8): it lets an agent give budget back. Requests are view state for the session (VIEWS.md: a reader's view state, never a
document event).

### 4.5 The budget picks levels deterministically

Cost is the rendered size of a target at a level, in characters (pure, no tokenizer in the library); a consumer that has a tokenizer passes a cost function,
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

The tokenizer used by the offline count (the engine's own, recorded with the numbers); whether the boilerplate classifier is data (a declarative rule set,
BLOCK_DISCOVERY 4.3) or code first; how a tree-sitter provider (D3) maps its container and access nodes onto the same targets (it should be a provider change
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

Each: test written first and seen failing; quick tier green; no consumer change needed unless said.

| slice | what | test (`test_outline` unless named) | switch |
|---|---|---|---|
| **F0** | Fix the section 2 defects: one marker reader for views and claims (comment styles, unnamed and named ends, name = first word, comments and strings skipped, duplicates and mismatches reported, no dropped node); `regionView` opens qualified and region-qualified names, refuses ambiguous ones, never folds under three lines, folds Python bodies whole, caps labels, reports `partial`, ends with the request footer; `answerRead` reads a region by name | the sixteen named in section 2 (`test_claims` for `region-set-same-for-every-caller` and `region-nesting-dotted-agrees-with-position`); `region-fold-full-file` changed for defect 8 | none: `regionView` has no caller; claims change only for texts with the faulty markers |
| **F1** | A view returns its folds as data beside the text; the fold line pinned as an R-REN rendering | `fold-view-structured-matches-text` | none (additive); Sub0Squad's `compactFolds` moves to the data behind its `SUB0SQUAD_FOLDS` |
| **F2** | Container nodes (class, struct, namespace, enum; Python `class`), access sections, declarations without bodies, boilerplate ranges, from the heuristic providers (`braces@5`, `indent@3`) | `container-nodes-identities-unchanged` (the identity index and `foldRegions` byte-identical over the repository, as D0's dump) | none, gated by the byte-identical dump |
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
| the `bool python` parameters and `isPythonPath` callers | the language chosen from the path | F3 |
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
| a view over many files | **not built** (CANVAS.md "Not built": a cross-file outline) | |

So the tree, the per-file pins and the per-file views exist; what is missing is one rendering that walks the tree and calls the per-file view for each open file.

### 11.2 Folder and file as targets

They nest above the targets of 4.1: folder, then file, then region, namespace and class, then function. Same five levels, each a superset of the one below:

| level | folder | file |
|---|---|---|
| **L0 line** | `src/net/  14 files` | `src/net/http.cpp  412 lines` |
| **L1 names** | L0 plus its children's names, subfolders first, capped (`+12 more`) | L0 plus its summary (11.7) and its top-level targets' names, capped: the outline as one line |
| **L2 signatures** | each child at L1 | the top-level targets at L2 (today's `sectionView` with nothing open) |
| **L3 declarations** | each child file at L2, subfolders at L1 | every line that is not a function body |
| **L4 full** | opened: each child at its own policy level | the text |

Opening a folder opens **one level**: its files take their own levels, so a folder at L4 never pulls a subtree's text into the view. Every ancestor folder
of a shown file shows at least its L0 line, so the surface keeps the shape of the tree. A file header names its revision (`=== src/net/http.cpp r7 ===`).

### 11.3 Runs: the files in between

A **run** is a maximal sequence of consecutive siblings in one folder (11.5's order), all at L0, none named by the task or a request. It renders as one line:
`… 37 files: a.cpp .. z.cpp (src/util/)`. A folder all of whose children would be one run shows as its own L0 line instead. A run never crosses a folder (so
it has one address and its counts come from one folder). It is the merge step of 4.5 ("adjacent L0 siblings merge into their parent's L0") made addressable:
derived by the view, never stored, never a block or an identity. Expanding a run lists its members at L0, paged as `tree` is.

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

**F8:** `surfaceView(source, pin, spec)` over a small source interface (a folder lookup, a text by path and revision, a cached outline) that `QueryDocument`
implements, and a `Canvas` with a `Pin` through an adapter that builds the tree once (fine at run size; the query document at repository size). Tests, written
first and seen failing: `test_outline` `surface-view-runs-and-addresses` (3 folders, 12 files; two files open in different folders show at their levels under
headers with per-file numbers; the rest collapse to one run per folder; a READ of a run lists it; `READ path#name` in a folded file opens it; a bare name in
two files is refused naming both; the same bytes twice) and `surface-view-deterministic-order` (`a.txt` and `a/` in the tree order, unlike `paths()`); metric
`surface-view-cost-proportional` (10^5 files in 10^3 folders: `visited` grows with the open files and their depth, not with the file count). Switch: none in
Canvas; Sub0Squad behind `SUB0SQUAD_FOLDS=surface`; the viewer as a view definition (backlog item 1).

### 11.10 Owner choices (default in bold)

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
| M1 | `markers.cpp` / `markers.hpp` out of `blocks.cpp`, still in module `blocks`; `test_blocks` takes the outline, language and marker cases | existing cases pass unchanged; `blocks` has its own tests |
| M2 | a module **`folding`** (`DEPENDS blocks support`): fold regions, the views, read requests and answers; `test_folding`; bench rows `foldRegions` (moved), `marker read`, `region view` | module boundary check; `ctest -L area:folding`; timing rows recorded on a quiet machine |
| M3 | F1 in that module: a view is computed as data, then rendered by one renderer; one name resolver for views and reads; `elidedText` uses the renderer | `fold-view-structured-matches-text`; the three views' output unchanged on a corpus dump |
| M4 | a command to render a view from a file (`sub0canvas fold <file> [--open name]`), the bench-side tool for syntax and level trials (F7) | an `app` test on a fixture |
| then | F2, F3 (one `foldView` over a list of files), after which `foldedView`, `sectionView`, `regionView` and the `bool python` calls go once Sub0Squad has moved | section 11.0 |

Skeletons (`expandSkeleton`) stay in `replies`. **Maintenance to plan in:** Sub0Squad builds against this checkout and calls `foldRegions`, `sectionView`,
`answerRead`, `isPythonPath` and the marker reader (its `canvas_agent.cpp`, `fork.cpp`, `shared_page.cpp`), so M1 and M2 keep the public headers' names until
it has moved, and each step is checked against its suite.
