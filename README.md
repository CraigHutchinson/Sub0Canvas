# Sub0Canvas

Sub0Canvas is a C++ library and a set of viewers for revisioned source and **layered documents**. In a layered document, diagnostics, review notes
and other items attach to stable block IDs and resolve to source lines at the selected turn. Its first producer and consumer is
[Sub0Squad](https://github.com/CraigHutchinson/Sub0Squad).

**[Features and use cases](docs/FEATURES.md):** what it does today, what is planned, and the problems it is for.

- **Explore layers and history.** Open `index.html` in a browser, then load the demo, drop files onto the page, or open an attempt directory.
- **Browse a local Git revision.** Start the [Web Git browser](#viewing-a-local-git-repository) or build the [optional Qt viewer](#optional-native-desktop-viewer).

![Native Qt viewer browsing Sub0Canvas, with lib/src/query.cpp open and the pageSize block highlighted at lines 372–384](docs/screenshots/desktop-git.png)

The native viewer browsing the full Sub0Canvas tree at `0994ada`, a revision with 668 committed files.

## Web viewer for layered documents

![The Web demo shows an issue with eight anchors and a batch fix preview](docs/screenshots/one-to-many.png)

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
canvas/<path>.r<N>      every revision's text (in the name, '%' is written '%25' and '/' is written '%2F')
```

```jsonc
{"schema":"layered-doc-1","turn":3,
 "files":{"src/parser.cpp":{"revision":5,"revisionId":"r5","textId":"text-5"}},
 "texts":{"text-5":"..."},                                                                  // each text once per attempt, by its content id
 "blocks":[{"id":"b2","path":"src/parser.cpp","name":"Parser::parseNumber","signature":"int Parser::parseNumber()","first":42,"last":47}],
 "retired":[{"id":"b1","path":"src/parser.cpp","name":"isDigit","mergedInto":"b2"}],          // "" = its items are orphans
 "eventsFrom":4,
 "events":[{"turn":3,"carry":"merged","id":"b1","path":"src/parser.cpp","name":"isDigit","detail":"b2"}], // since the previous turn
 "layers":{"issues":[{"id":"issues/warning/3f","number":1,"kind":"warning","title":"...","detail":"...",
                      "anchors":[{"blockId":"b4","path":"src/parser.cpp","line":18,"confidence":"exact"}]}]}}
```

You can open a whole workflow folder. Each directory that holds `layers/turn-N.json` becomes its own document, and you pick one from the drop-down.
Loose turn files (dropped without their folders) also load. Malformed files are listed at the top of the page instead of stopping the load.

### The fields beyond the basics

The library's producer (`layeredJson`, `sub0canvas snapshot`) writes the rows marked *written*; the viewer reads every row. The rows it needs are in the shape above; the others are optional.

| Field | Where | Purpose |
|---|---|---|
| `id` | layer item | *Written, required.* A stable item identity across turns: *Trace across turns* and merge bookkeeping rest on it. |
| `column` | anchor | *Written* when the compiler names it. Keeps several sites on one line apart (three `peek()` calls in one `while`). |
| `endLine`, `endColumn` | anchor | *Written* when the diagnostic gives a range (`col-endcol`, or a `^~~~` underline): the end, the column just past the last character. |
| `revisionId` | file | *Written, required*, with `revision` (the number). The revision as an opaque string (`r<n>` unless the producer names another; `sub0canvas snapshot` writes the commit). |
| `textId`, `texts` | file, turn | *Written, required.* `textId` identifies the text by content. Writers send each text in the `texts` table when it first appears in the bundle. |
| `eventsFrom` | turn | *Written, required.* The position in the whole log where this turn's `events` start: `events` are per turn. The viewer reports a gap. |
| `policies` | turn | *Written* when the producer names them: `{role: name@version}` of what made the turn. |
| `layerMeta` | turn | *Written.* `{layer: {label, description, producer}}`; the library describes `issues`, the caller any other. |
| `fix` | item, or an anchor to override the item's | `{"kind":"regex","pattern","replacement","flags","summary"}`: a proposed fix to apply at every anchor. |
| `mergedFrom` | item | The item keys a unified report was built from. |

## Development

```bash
npm test             # node:test, no dependencies (Node 20+)
npm run fixtures     # regenerate every generated fixture (fixtures:demo, fixtures:mirror; fixtures/README.md)
npm run serve        # prints the link to open: needed for ?bundle=<url> (a JSON array of {path, text}, as `npm run mirror -- canvas` writes),
                     # the live and archive providers, the Git browser, the folding lab, and browsers that refuse scripts from file://
node tools/screenshots.mjs   # regenerate the Web demo screenshots with headless Edge or Chrome
```

### The local server

`npm run serve` listens on this machine only and prints a link such as `http://127.0.0.1:8765/index.html#token=...`. **Open that link**; the tab keeps the
token, so the other `127.0.0.1:8765` addresses on this page then work in it. The token is new on every start. Without it the server sends only the
viewer's own files: reading a repository or a store, running a command and reading built output under `out/` all need it, from this server's own pages.

A request names a repository, never a path: `self` is this one, and others are registered locally in `.git/sub0canvas/repos.json`
(`{"name": "path"}`) or `SUB0CANVAS_REPOS`, so a private repository's location never enters this tree. The page's header has a picker of the registered names. `npm run serve -- --live ROOT` or
`--archive DIR` adds an [event source](docs/QUERY.md#live-scoped-event-provider). It only reads unless you say who it acts for: `npm run serve -- --as
person/yourname` lets the page change files of the working tree, join a review and see who else is in it ([the server](docs/QUERY.md#the-server-and-its-sessions)).

| Path | What it is |
|---|---|
| `src/model.js` | Pure model: loading, validation, a per-turn index (live and retired blocks, anchors keyed by the block they *resolve* to through merges), and the queries (`attachedTo`, `fanOut`, `blockHistory`, `itemTrace`, `duplicateGroups`, `unify`, `previewFix`). It is a classic script and a CommonJS module, so the page and the tests load the same file. |
| `src/view.js` | The page: plain DOM, re-rendered from one state object kept in the URL hash. |
| `src/boot.js`, `src/local-session.js` | What `index.html` opens from its address, and the local server's token in a page. |
| `tools/serve.mjs`, `tools/guard.mjs` | The local server, and what it answers to whom. |
| `src/extensions.js` | [Data-only viewer extensions](docs/clean/views-and-extensions/README.md) for pages and panels. |
| `src/commands.js` | A page's half of a command: prepare, confirm, run once. The edit of a working tree uses it. |
| `tools/gen-fixtures.mjs` | The demo story in four turns, with block lines computed from the source text: a SYMBOL edit, a batch regex fix, a rename, a whole-file rewrite with a signature change, a merge, an orphan, a revival, a 1-N issue (8 anchors, 2 files), duplicate review notes, and prose and decision layers. |
| `tools/mirror/` | The synthetic mirror: a seeded, invented project with real-world repository shape, a topic of pull requests and its exact truth, as a git repository, a canvas, a data source or a forge plan ([docs/MIRROR.md](docs/MIRROR.md)). `npm run mirror -- <mode>`. |
| `test/` | Model tests against the demo, plus a check that the committed fixtures match the generator. |

The page uses classic scripts, not ES modules, so it runs when opened straight from disk. The demo is bundled into `fixtures/demo.js` for the same reason.

### Interactive folding lab

A lab for the folding model and saved views, not a product page. The Canvas viewer folds a repository's files the same way (`index.html?repo=`): choose a level
above the code, give one scope another level, open a folded row, then undo or fold back. A Markdown file has a **Rendered** button: a click on a paragraph,
list or table there selects its section. Links to web and mail addresses open; other links and pictures are shown as text.

Build the CLI, run `npm run serve`, and open the [folding lab](http://127.0.0.1:8765/fold-lab.html).
It opens a small route-planning project with Python, CMake and Markdown files. Choose a folder and file on the left, change
the file summary, or apply a detail level to a named target or line range. In the canvas, use a line gutter to select its
range. Select a named scope and choose its **Summary level**. **Apply level to** selects the scope itself, its direct children, or its entire subtree.
Drag a sidebar level chip horizontally to preview a level and vertically to preview its application scope. A collapsed parent can keep its children's levels until you open the parent again.
Use **Reveal range** for a positional source range and **Undo scope change** to restore earlier choices.
**Raw command** shows a terminal replay from the checkout root and its JSON equivalent, without superseded actions. Open **Command** on an applied action
to replay that action by itself. For an active saved view, both show requests for the current projection session. **Raw canvas text** uses range prefixes such as `8-9| __init__`;
choose which source lines are numbered. **Copy canvas** copies the selected text format.
The canvas compacts adjacent blank lines into the surrounding rows and preserves their source coordinates and copied text.
Adjacent body folds share their single-line function or method signature. **File structure** shows the same hierarchy the
fold planner uses. **Auto-expand bodies up to (lines)** defaults to zero.
The view budget limits rendered content. A requested unfold takes priority over background detail, and recent requests take precedence when space runs out. The planner keeps at least a one-line summary per visible range. The lab reads its tracked sample files.

**Run checks** exercises the scenarios declared in [the capability manifest](fixtures/fold-lab/capabilities.json). When
both API modes are configured, it also compares their rows and rendered text. The controls, API choices, and scenarios
come from that manifest. Both modes call the same C++ folding utility through `sub0canvas fold --request` or
`sub0canvas.fold_json(request_json)`. The utility takes JSON containing `path` (language detection), `text` (inline source),
`level`, optional `budget` (bytes), and optional ordered `requests`. Each request supplies a `target` and a `kind`.
Use `{"target":"src/routes.py#Route/*","fold":"names"}` to set an exact level or `{"reveal":"8-9"}` to reveal a positional range. Add `autoExpandBodyLines` only for a positive limit.
The result carries `path`, `rendered`, and structured `rows` with source line numbers or fold ranges. See the
[folding request contract](docs/FOLDING.md#44-requests) for the text options and existing client commands.

From a checkout, a terminal or shell agent can read a file and choose its level directly:

```sh
sub0canvas fold src/routes.py context
sub0canvas fold src/routes.py context --fold 'src/routes.py#Route/*' names --reveal 8-9
sub0canvas fold src/routes.py full --file tests/test_routes.py --workspace-budget 512 --reveal 'src/routes.py#12-15'
sub0canvas fold . names --fold src/ declarations                  # the project, one folder opened further
sub0canvas fold src declarations --rev HEAD~1                     # a folder as a commit holds it
```

A folder or `.` folds the tree (git's, else the directory's) and prints repository paths, which `--fold` takes back: `DIR/`, `DIR/**`, `PATH`,
`PATH#NAME`. `context` is the signatures/headings level. Quote wildcard targets in the shell. Run `sub0canvas fold --help` for text and budget options.

For an out-of-tree build, set `SUB0CANVAS_EXE` to the built CLI. To enable the Python SDK mode, set
`SUB0CANVAS_SDK_PYTHON` to the Python interpreter used for the SDK build and `SUB0CANVAS_SDK_PATH` to the build's
`python` directory before running the server.

Open **Saved views** in the lab, filter by tag, and append **Maths & Geometry** as a reference or an independent copy.
The current file and the appended files appear in one budgeted canvas. Select a file heading to work on its folds.
Publish an example view or geometry-index update in a second tab to test how a reference follows changes. Choose **Preview update** and **Accept update**, or enable automatic follow
for the selected resource. **Copy bookmark** captures exact accepted revisions. The CLI evaluator is
`sub0canvas view < request.json` and the SDK equivalent is `sub0canvas.evaluate_view_json(request_json)`.
See the [saved-view contract](docs/VIEWS.md#9-saved-definitions-composition-and-catalog-review) for composition and replay.


## Viewing a local Git repository

`.claude/launch.json` starts the same server on port 8765 for an editor preview. It is written for Windows: it puts `C:/msys64/ucrt64/bin` first on `PATH`, which
the built tools need. On Linux run `node tools/serve.mjs 8765`.

Build the C++ targets and run `npm run serve`, then open [the viewer on this repository](http://127.0.0.1:8765/index.html?repo=self&rev=HEAD).
It pins one commit, lists folders and reads files as they are opened, outlines each file into blocks and can fold it to declarations, context or
names. The address then names the commit, so a copied link stays on it. Add `&backend=libgit2` if that backend is enabled in the build. `self` is
the repository serving this checkout.

### Fold a local source file

The optional open names select marker regions or region-qualified blocks. The command reads the file in the current worktree and keeps its source line numbers.

```sh
build/default/sub0canvas fold app/fold.cpp
```

### Fold a workspace for a Copilot agent

When this repository is open in a Copilot SDK host that discovers project extensions, `.github/extensions/sub0canvas-fold/` contributes the
read-only `sub0canvas_fold_workspace` tool. It accepts one to 16 workspace-relative paths in order, folds them into one shared-budget view, and
can reveal a source line range in the first file. Build `sub0canvas` at `build/default` or set `SUB0CANVAS_EXE` to the executable from an external build.
The project extension reads the live worktree and checks the file sizes against an 8 MiB source limit. HTML uses the fallback outline. See the
[Copilot CLI extension SDK](https://github.com/microsoft/copilot-sdk/blob/main/nodejs/docs/agent-author.md) for host support.

### Export a scoped history to the layered Web viewer

`sub0canvas snapshot` (built with the library, `app/`) turns the recent history of part of a local repository into a bundle the viewer opens:
one turn per commit that touched the pathspec, the library's block identities carried across them, and a `commits` layer anchoring each commit to
the blocks it changed. A merge commit is titled by the change it merges. A pathspec is required (a view is scoped, never the whole repository), and
`--max-files` and `--history` bound the size. `--worktree` adds the uncommitted state of the pathspec as a last turn,
untracked files included and ignored ones left out.

```bash
build/default/sub0canvas snapshot --repo ../SomeRepo --history 8 -- src/parser > out/parser.bundle.json
```

Open the bundle with the viewer's **Open files**. It is an export of a small scope's history, not a way to browse a repository
(`index.html?repo=` does that).

### Native block table from Git

`sub0canvas history --repo . --max 10 --blocks-binary -- app` writes a versioned binary table of live blocks to standard output.
The same command with `--blocks` writes the JSON history view. See [Git replay and frontends](docs/BACKBONE.md#git-replay-and-frontends).

### Optional native desktop viewer

Install Qt 6.4 or newer with Widgets development files, then enable the CMake target. Set `CMAKE_PREFIX_PATH` if Qt is outside the system search path.

```sh
cmake --preset default -DSUB0CANVAS_BUILD_DESKTOP=ON -DSUB0CANVAS_USE_LIBGIT2=ON
cmake --build --preset default --target sub0canvas_desktop
./build/default/sub0canvas-desktop /path/to/repository HEAD
```

Open a repository with **Browse…** or enter a local path and revision. Expand a folder to load its files. Select a file to see its source
and block outline, then select a block to jump to its lines. The app can also use the Git CLI when built without libgit2.
See [native desktop browsing](docs/GIT_SOURCE.md#native-desktop-viewer) for shortcuts and tests.

<details>
<summary>Watch folder expansion and block navigation</summary>

![An eight-second walkthrough expands lib/src, opens query.cpp, highlights its pageSize function, then jumps to the Architecture heading in docs/AUTHORING.md](docs/screenshots/desktop-git-walk.gif)

</details>

## Which files are not outlined

`sub0canvas coverage` counts the files of a revision that no tree-sitter grammar reads, by language and by reader:

```bash
build/default/sub0canvas coverage --repo ../SomeRepo
```

## What is declared, and where a name is used

`declared` lists the functions and types of a revision with their signatures and the first line that describes each. `uses` reports every place a name is
written as a call, a reference, a type or an import. It errs towards reporting and does not say which definition is meant, and it names the files it could
not read reliably, so "no uses" can be judged.

```bash
build/default/sub0canvas declared --repo ../SomeRepo -- src
```

```bash
build/default/sub0canvas uses Parser::term --repo ../SomeRepo
```

## Agent review from the command line

`sub0canvas review` lets a person or an agent take part in a review round in one repository, with no server: comment on a committed line, read what is new,
reply, set states and acknowledge. The events are kept in git refs (`refs/sub0canvas/`, and `refs/sub0canvas-local/` for what must never be pushed). The
command never fetches or pushes, and git's default refspecs carry neither.

```bash
build/default/sub0canvas review comment --as person/owner --anchor lib/src/store.cpp:12 --body "Why is this a copy?"
build/default/sub0canvas review subscribe --as agent/reviewer --sub reviewer
build/default/sub0canvas review inbox --as agent/reviewer --sub reviewer
```

`sub0canvas review --help` lists every command and is written to be enough for an agent on its own ([the agent smoke](docs/TESTING.md#the-agent-smoke)). The
design and what is built are in [docs/AGENT_REVIEW.md](docs/AGENT_REVIEW.md).

### Optional Python viewer and browse API

Build with Python 3.10 or newer, its development headers, and pybind11 3.0.1 or newer. Install PySide6 for the desktop app.

```sh
cmake --preset default -DSUB0CANVAS_BUILD_PYTHON=ON -DSUB0CANVAS_USE_LIBGIT2=ON
cmake --build --preset default --target sub0canvas_python
PYTHONPATH=build/default/python python3 -m sub0canvas . HEAD
PYTHONPATH=build/default/python python3 -m sub0canvas.walk . HEAD
```

The importable API includes a context-managed `BrowseSession` and typed file, tree and block results. The walker runs without Qt.
The app shares the native viewer's layout, pinned source ranges and paging. Enable the bundled panel with `--block-details`.
For the API and frontend comparison, see [Python desktop viewer](docs/GIT_SOURCE.md#python-desktop-viewer).

## Scope archives from the command line

Seal a directory-backed run after its writers close, then archive it to a new directory outside the live scope root.

```sh
sub0canvas scope seal ./live project/run
sub0canvas scope archive ./live project/run ./run-archive
sub0canvas scope verify ./run-archive
sub0canvas scope events ./run-archive > run-events.ndjson
```

Archiving leaves the live scope in place. Repeat `--body ID` to copy captured body files from the live root's body store. The `events` command verifies
the entire archive before writing any events and emits them in Canvas merge order. See [capture and lifetime](docs/sessions/capture-and-lifetime.md).

## The C++ library (`lib/`)

The canvas tooling that writes `layered-doc-1` lives here too, as a C++23 library, `sub0canvas::sub0canvas` (one static target per module, [docs/MODULES.md](docs/MODULES.md)). It works on its own and does not depend on Sub0Squad. Sub0Squad is its first consumer. Python and CMake block discovery use tree-sitter through the C++ language registry, with the parsers built privately from pinned C sources.

| Header | What it is |
|---|---|
| `sub0canvas/outline.hpp` | Folded views of source files (`foldView` and its levels and overlays; the older `foldRegions`, `foldedView`, `sectionView`), READ requests and their answers, and skeleton expansion. |
| `sub0canvas/edits.hpp` | Search/replace and line edits applied to a set of files (`applyEdits`), with tolerant matching. |
| `sub0canvas/canvas.hpp` | The revisioned canvas: files at revisions, transactions (LINES, AFTER, SYMBOL), conflict detection, the revision log, and the reply parser. |
| `sub0canvas/doc_layers.hpp` | Stable block ids (`BlockIndex`: reconciliation through edits, rewrites, renames, splits, merges and moves), layers and items with 1-N anchors, the issues layer, summaries, the first issues inline (`layerInline`) and READ ISSUE detail, and the `layered-doc-1` writer. |

All 46 public headers, grouped by what they are for: [docs/HEADERS.md](docs/HEADERS.md).

Before those commands will run, you need:

| Need | Version / notes |
|---|---|
| Platform | Windows or Linux. On Windows the toolchain is MSYS2 MinGW UCRT64; macOS does not build yet. |
| Compiler | A C++23 compiler. GCC 14 or newer is the floor (`std::println` needs `<print>`); Clang and MSVC also build. |
| CMake | 3.24 or newer (3.25 or newer for the optional C++26 reflection verifier). |
| Generator | Ninja, as in the commands below. |
| Git and network | A first configure fetches the dependencies through CPM: simdjson and Tree-sitter with its grammars for the library, and Sub0Platform, Sub0Fabric and Sub0Perf for the tests and benchmarks. `CPM_SOURCE_CACHE` shares the tagged ones between builds. |
| On Windows | Put `C:/msys64/ucrt64/bin` first on `PATH`, or the build stops at `sub0canvas_toolchain_check`, which names the directory. |

Only for the optional parts: Node 20 or newer for the Web viewer, its tests and the tools ([Development](#development)); Qt 6.4 or newer, with the Widgets development files, for the [desktop viewer](#optional-native-desktop-viewer); and Python 3.10 or newer with its development headers, plus pybind11 3.0.1 or newer, for the [Python viewer](#optional-python-viewer-and-browse-api) — with PySide6 installed for that viewer's desktop app.

```bash
cmake --preset default -G Ninja   # fetches the dependencies through CPM (set CPM_SOURCE_CACHE to share a cache)
cmake --build --preset default
ctest --preset quick
```

On Windows, select the `default` configure preset in VS Code. To change generators or compilers in an existing build directory, run **CMake: Delete Cache and Reconfigure** first.

To consume the library from another CMake project, name a release tag (the Sub0 projects follow `main` while in development):

```cmake
CPMAddPackage(NAME Sub0Canvas GIT_REPOSITORY https://github.com/CraigHutchinson/Sub0Canvas.git GIT_TAG v0.5.0)
target_link_libraries(my_target PRIVATE sub0canvas::sub0canvas)
```

`ctest --preset quick` runs the library's tests and, when node is installed, the viewer's (`test_viewer`); `ctest --preset full` adds the tests
labelled `full` (the consumer rung, `test_consumer_mock_squad`). The generated attempts in `fixtures/mock/` are checked by the viewer's tests and replayed
through the library (`test_attempt_replay`).

**CI** and the local pre-push gate follow the family strategy; the tiers and triggers are in [AGENTS.md](AGENTS.md), "Rules", and in the workflow headers.

When the consumer already provides `simdjson::simdjson`, that target is reused. For local development, set `CPM_Sub0Canvas_SOURCE` (the consumer's package name) to a checkout.

The library came from Sub0Squad (imported from its commit d54758f on 2026-11-17). Changes are made here first. Sub0Squad follows `main` during development, and a production release pins a tag ([docs/INTEGRATION.md](docs/INTEGRATION.md)).

## Documentation

What it does and will do: [docs/FEATURES.md](docs/FEATURES.md). Start with [AGENTS.md](AGENTS.md) (working here: layout, style, rules) and [docs/RESUME.md](docs/RESUME.md) (where it stands).

Every document, with what it holds, is listed once: in [AGENTS.md](AGENTS.md), "What this is".

Which document answers which question: [docs/README.md](docs/README.md).

The command line is documented once, in [docs/CLI.md](docs/CLI.md).

What changed, by version: [CHANGELOG.md](CHANGELOG.md).

## Licence

MIT, see [LICENSE.md](LICENSE.md). `protocol/` also carries its own copy ([protocol/LICENSE](protocol/LICENSE)), so it can be taken on its own.
