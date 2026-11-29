# Sub0Canvas

A library and a viewer for **layered documents**: a codebase held as revisioned files, seen through any number of layers (code, gate issues,
review notes, prose per function, decisions, pull requests, or anything else). Its first producer and consumer is
[Sub0Squad](https://github.com/CraigHutchinson/Sub0Squad)'s canvas worker; the design ahead (AGENTS.md) makes it the place where agents, people and
sources such as git and GitHub meet. Each layer binds to **stable block ids**, never to line
numbers. Lines are resolved only when the view renders.

It is a static web app with no build step and no dependencies. Open `index.html`, then open an attempt directory, drop its files on the page, or load
the demo.

![One issue anchored at eight call sites, stepping through the anchors, with a batch fix preview](docs/screenshots/one-to-many.png)

## What you can do with it

| | |
|---|---|
| **Centre on any layer** | The left rail lists `code` plus every key of the turn file's `layers` object. The set is not hard-coded, so a new layer appears without a code change. |
| **Prose → code** | Every item has a *Show code* callout attached to its card. The callout shows the block the item is anchored to, resolved to that turn's lines. |
| **Code → layers** | Select a block (in the code, the block list or a callout). The inspector lists every item in every layer anchored to it, including items that still name a block merged into it. |
| **A block's history** | For each turn: what happened to the id (added, kept, renamed, resigned, merged, retired, revived), the canvas revisions that touched its file, whether its text changed, and which layers had items on it. |
| **1-N items** | One item can have many anchors across blocks and files. The card shows the fan-out (`1→8`). The callout steps through the anchors (◀ ▶ or `[` `]`) and groups them by file. |
| **Batch fixes** | An item with a `fix` (a regex) previews the change at every anchored line. The viewer only previews it. The producer applies it. |
| **Duplicates → one report** | Items in a layer that look like the same finding (same kind, similar title, a block in common) are flagged. *Preview unified report* merges them into one item with the union of their anchors. |
| **Trace an item** | Follow one item through the turns: when it appeared, how its anchors moved, and when it went away (fixed). |

Every view is a URL hash (`#turn=3&centre=prose&block=b2&item=prose%23prose-isdigit`), so a view can be linked or reloaded. `,` and `.` step through turns.

### Prose → code

![A prose item that spans three functions; its callout shows the code at anchor 1 of 3](docs/screenshots/prose-to-code.png)

### Code → layers, and the history of a block

`parseNumber` (b2) at turn 3. The block was renamed from `number` at turn 2, then absorbed `isDigit` (b1) in the turn 3 rewrite, so the isDigit
prose now lands here.

![The code view with per-block layer badges and the inspector showing b2's attachments and history](docs/screenshots/code-to-layers.png)

![printResult (b6) retired at turn 3, its prose orphaned, and revived at turn 4](docs/screenshots/block-history.png)

### Orphans and duplicates

![At turn 3 the printResult prose is an orphan: its block retired without a successor](docs/screenshots/merge-orphan.png)

![Two review notes about the same line, merged into one unified report](docs/screenshots/duplicates.png)

## Input: `layered-doc-1`

The viewer reads what Sub0Squad's canvas writes in each attempt directory (`<home>/state/workflows/w-*/items/<item>/attempt-N/`):

```
layers/turn-N.json      one snapshot per turn
canvas.json             the revision log  {"files":{path:rev},"log":[{path,by,revision,base,from,to,delta}]}
canvas/<flat>.r<N>      every revision's text ('/' in the path flattened to '_')
```

```jsonc
{"schema":"layered-doc-1","turn":3,
 "files":{"src/parser.cpp":{"revision":5,"text":"..."}},
 "blocks":[{"id":"b2","path":"src/parser.cpp","name":"Parser::parseNumber","signature":"int Parser::parseNumber()","first":42,"last":47}],
 "retired":[{"id":"b1","path":"src/parser.cpp","name":"isDigit","mergedInto":"b2"}],          // "" = its items are orphans
 "events":[{"carry":"merged","id":"b1","path":"src/parser.cpp","name":"isDigit","detail":"b2"}], // since the previous turn
 "layers":{"issues":[{"number":1,"kind":"warning","title":"...","detail":"...",
                      "anchors":[{"blockId":"b4","path":"src/parser.cpp","line":18,"confidence":"exact"}]}]}}
```

You can open a whole workflow folder. Each directory that holds `layers/turn-N.json` becomes its own document, and you pick one from the drop-down.
Loose turn files (dropped without their folders) also load. Malformed files are listed at the top of the page instead of stopping the load.

### Optional fields the viewer understands

The library's producer (`layeredJson`, `sub0canvas snapshot`) writes the rows marked *written*; the viewer reads every row and works without any of them. A file in the first version's shape (numbers, inline texts, cumulative events) still loads:

| Field | Where | Purpose |
|---|---|---|
| `id` | layer item | *Written.* A stable item identity across turns. It enables *Trace across turns* and merge bookkeeping. Without it, items are matched by kind and title. |
| `column` | anchor | *Written* when the compiler names it. Keeps several sites on one line apart (three `peek()` calls in one `while`). |
| `endLine`, `endColumn` | anchor | *Written* when the diagnostic gives a range (`col-endcol`, or a `^~~~` underline): the end, the column just past the last character. |
| `revisionId` | file | *Written.* The revision as an opaque string (`r<n>` unless the producer names another; `sub0canvas snapshot` writes the commit). `revision` (the number) is still written; a file with only the id is numbered by the order its ids first appear. |
| `textId`, `texts` | file, turn | *Written.* `textId` is the text's git blob id. Texts are never inline: the turn's `texts` table holds each text the earlier turns did not carry. |
| `eventsFrom` | turn | *Written.* The position in the whole log where this turn's `events` start: `events` are per turn. A cumulative list (no `eventsFrom`, or `eventsFrom` 0 in every turn) is read as per turn too. Read the block event history by concatenating the turn slices in order. |
| `policies` | turn | *Written* when the producer names them: `{role: name@version}` of what made the turn. |
| `layerMeta` | turn | *Written.* `{layer: {label, description, producer}}`; the library describes `issues`, the caller any other. |
| `fix` | item, or an anchor to override the item's | `{"kind":"regex","pattern","replacement","flags","summary"}`: a proposed fix to apply at every anchor. |
| `mergedFrom` | item | The item keys a unified report was built from. |

## Development

```bash
npm test             # node:test, no dependencies (Node 20+)
npm run fixtures     # regenerate every generated fixture (fixtures:demo, fixtures:mirror; fixtures/README.md)
npm run serve        # http://127.0.0.1:8765 (only needed where a browser refuses scripts from file://, or for ?bundle=<url>: a JSON
                     # array of {path, text} the page loads at start, as `npm run mirror -- canvas` writes)
node tools/screenshots.mjs   # regenerate docs/screenshots with headless Edge or Chrome
```

| Path | What it is |
|---|---|
| `src/model.js` | Pure model: loading, validation, a per-turn index (live and retired blocks, anchors keyed by the block they *resolve* to through merges), and the queries (`attachedTo`, `fanOut`, `blockHistory`, `itemTrace`, `duplicateGroups`, `unify`, `previewFix`). It is a classic script and a CommonJS module, so the page and the tests load the same file. |
| `src/view.js` | The page: plain DOM, re-rendered from one state object kept in the URL hash. |
| `tools/gen-fixtures.mjs` | The demo story in four turns, with block lines computed from the source text: a SYMBOL edit, a batch regex fix, a rename, a whole-file rewrite with a signature change, a merge, an orphan, a revival, a 1-N issue (8 anchors, 2 files), duplicate review notes, and prose and decision layers. |
| `tools/mirror/` | The synthetic mirror: a seeded, invented project with real-world repository shape, a topic of pull requests and its exact truth, as a git repository, a canvas, a data source or a forge plan ([docs/MIRROR.md](docs/MIRROR.md)). `npm run mirror -- <mode>`. |
| `test/` | Model tests against the demo, plus a check that the committed fixtures match the generator. |

The page uses classic scripts, not ES modules, so it runs when opened straight from disk. The demo is bundled into `fixtures/demo.js` for the same reason.

## Viewing a local git repository

`sub0canvas snapshot` (built with the library, `app/`) turns the recent history of part of a local repository into a bundle the viewer opens:
one turn per commit that touched the pathspec, the library's block identities carried across them, and a `commits` layer anchoring each commit to
the blocks it changed. A pathspec is required (a view is scoped, never the whole repository), and `--max-files` and `--history` bound the size.

```bash
build/default/sub0canvas snapshot --repo ../SomeRepo --history 8 -- src/parser > out/parser.bundle.json
```

`npm run serve` also serves snapshots straight from git, so no copy of the code is written:
`http://127.0.0.1:8765/?bundle=%2Fsnapshot%3Frepo%3Dself%26paths%3Dlib%2Fsrc`. Repositories are named, never given by path in a request: `self`
is this one, and others are registered locally in `.git/sub0canvas/repos.json` (`{"name": "path"}`) or `SUB0CANVAS_REPOS`, so a private
repository's location never enters this tree.

### Optional native desktop viewer

Install Qt 6.4 or newer with Widgets development files, then enable the CMake target. Set `CMAKE_PREFIX_PATH` if Qt is outside the system search path.

```sh
cmake --preset default -DSUB0CANVAS_BUILD_DESKTOP=ON -DSUB0CANVAS_USE_LIBGIT2=ON
cmake --build --preset default --target sub0canvas_desktop
./build/default/sub0canvas-desktop /path/to/repository HEAD
```

Open a repository with **Browse…** or enter a local path and revision. Expand a folder to load its files. Select a file to see its source
and block outline, then select a block to jump to its lines. See [native desktop browsing](docs/GIT_SOURCE.md#native-desktop-viewer) for shortcuts and tests.

## The C++ library (`lib/`)

The canvas tooling that writes `layered-doc-1` lives here too, as a C++23 static library, `sub0canvas::sub0canvas`. It works on its own and does not depend on Sub0Squad. Sub0Squad is its first consumer.

| Header | What it is |
|---|---|
| `sub0canvas/outline.hpp` | Folded views of source files (`foldRegions`, `foldedView`, `sectionView`), READ requests and their answers, and skeleton expansion. |
| `sub0canvas/edits.hpp` | Search/replace and line edits applied to a set of files (`applyEdits`), with tolerant matching. |
| `sub0canvas/canvas.hpp` | The revisioned canvas: files at revisions, transactions (LINES, AFTER, SYMBOL), conflict detection, the revision log, and the reply parser. |
| `sub0canvas/doc_layers.hpp` | Stable block ids (`BlockIndex`: reconciliation through edits, rewrites, renames, splits, merges and moves), layers and items with 1-N anchors, the issues layer, summaries, the first issues inline (`layerInline`) and READ ISSUE detail, and the `layered-doc-1` writer. |

```bash
cmake --preset default -G Ninja   # fetches simdjson through CPM (set CPM_SOURCE_CACHE to share a cache)
cmake --build --preset default
ctest --preset quick
```

On Windows, select the `default` configure preset in VS Code. To change generators or compilers in an existing build directory, run **CMake: Delete Cache and Reconfigure** first.

To consume the library from another CMake project, pin it to a tag:

```cmake
CPMAddPackage(NAME Sub0Canvas GIT_REPOSITORY https://github.com/CraigHutchinson/Sub0Canvas.git GIT_TAG v0.4.0)
target_link_libraries(my_target PRIVATE sub0canvas::sub0canvas)
```

`ctest --preset quick` runs the library's tests and, when node is installed, the viewer's (`test_viewer`); `ctest --preset full` adds any test
labelled `full` (none yet). The golden fixtures (`fixtures/golden/`, real Sub0Squad output) are checked by the viewer's tests.

**CI** follows the family strategy (CraigHutchinson/.github `docs/ci-strategy.md`): the smoke tier (`ci.yml`, one Linux job) on every push to `main`
and every pull request, documentation-only changes skipped; the full tier (`ci-full.yml`: Linux GCC and Clang, Windows MinGW-w64) on `v*` and
`milestone/*` tags, by dispatch, on a pull request labelled `ci:full`, and weekly only if `main` changed. Locally: activate the pre-push gate once
per clone with `git config core.hooksPath .githooks` (it checks private names, builds and runs the quick tier), prove it with
`python ../CraigHutchinson.github/tools/ci/hook_check.py --repo .`, and run `.ci/local.json` with that repository's `tools/ci/local_ci.py`.

When the consumer already provides `simdjson::simdjson`, that target is reused. For local development, set `CPM_Sub0Canvas_SOURCE` (the consumer's package name) to a checkout.

The library came from Sub0Squad (imported from its commit d54758f on 2026-11-17). Changes are made here first, tagged, and reach Sub0Squad through a pull request there ([docs/INTEGRATION.md](docs/INTEGRATION.md)).

## Documentation

Start with [AGENTS.md](AGENTS.md) (working here: layout, style, rules) and [docs/RESUME.md](docs/RESUME.md) (where it stands).

Every document, with what it holds, is listed once: in [AGENTS.md](AGENTS.md), "What this is".

### Native block table from Git

`sub0canvas history --repo . --max 10 --blocks-binary -- app` writes a versioned binary table of live blocks to standard output.
The same command with `--blocks` writes the JSON history view. See [Git replay and frontends](docs/BACKBONE.md#git-replay-and-frontends).
