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
| **F3** | `foldView(path, text, spec)` with the five levels and the two requests; the three existing views become presets of it | `fold-levels-superset`, `more-raises-one-level`, `fold-never-moves-a-block` | none in Canvas; Sub0Squad behind `SUB0SQUAD_FOLDS=levels` |
| **F4** | The deterministic budget picker | `fold-budget-deterministic` (same bytes twice, fits whenever the all-floor view fits, reports otherwise) | none |
| **F5** | Policy as data and in-text annotations on markers | `fold-policy-precedence` | none |
| **F6** | Store annotations and volatile regions anchored by `SourceAnchor` | `anchored-annotation-follows-edit`, `volatile-region-folds-like-marker` (`test_claims`: claimable) | consumer side `SUB0SQUAD_STORE=1` |
| **F7** | The syntax comparison of section 5 (Sub0Squad dogfood job); the offline token table here | offline: a `Sub0Canvas_Bench` metrics row per syntax and level; online: the squad's paired-seed scenario | `SUB0SQUAD_FOLDS=<arm>` |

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
