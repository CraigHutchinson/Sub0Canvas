# Local Git source and outline delivery

Status: built. The live outline over a named local Git repository, in JSON and native form; what is left is in [BACKLOG.md](BACKLOG.md) item 11.

The loopback viewer can now request a live outline from a named local Git repository. Both formats use the same `GitSource` and
`RevisionIndex`. The JSON arm uses the same block projection as query and snapshot. The binary arm uses the native protocol.

```text
/outline?repo=self&paths=app,lib/src&rev=<commit>&history=10&format=json
/outline?repo=self&paths=app,lib/src&rev=<commit>&history=10&format=native
```

The endpoint looks up repositories through the existing named allowlist. It requires relative, non-root paths, bounds the history window to
200 commits, times out after 30 s and caps responses at 64 MiB. It reports producer time with `Server-Timing`.
The Wasm outline experiment (`wasm/outline.html`) can pass either URL as its `frame`
parameter and choose `decoder=json`, `decoder=js` or `decoder=wasm`. The Node test checks full parity at a pinned revision, including
signatures, revision metadata and scope. The Git source test checks raw blob bytes, non-document objects and unavailable revisions.

```sh
GECKODRIVER=/path/to/geckodriver FIREFOX=/path/to/firefox node wasm/browser.mjs --git
```

## First live baseline

The loopback run pinned Sub0Canvas at `147851e`, scoped to `app` and `lib/src`, and replayed 10 commits. It produced 643 blocks from 60 file
reads. Git ran two revision probes, one scoped log, four diffs, one tree listing and two blob batches. Firefox 161 recorded 21 fresh navigations
per format.

| Decoder | Response bytes | Git producer p50 | First paint p50 / p95 |
|---|---:|---:|---:|
| JSON | 120,731 | 45.62 ms | 62 / 70 ms |
| JavaScript binary | 91,199 | 45.73 ms | 62 / 74 ms |
| Wasm | 91,199 | 45.63 ms | 63 / 71 ms |

This scope makes Git production the main measured cost. Keep the viewer default decision open for larger repositories, real HTTP compression,
and an adapter comparison that can distinguish Git walking, object reads, and replay.

## Views pinned at a commit

With the C++ app built and `npm run serve` running, open [the viewer on this repository](http://127.0.0.1:8765/index.html?repo=self&rev=HEAD).
`index.html?repo=NAME[&rev=REV][&backend=libgit2]` opens a local, read-only view pinned to one resolved commit ([the server](QUERY.md#the-server-and-its-sessions)). The root and each expanded folder
are requested as immediate-child pages. Opening a file requests its committed text, then its block ranges, and each text is read once by its content
id. A folding level other than `full` asks the server to fold the open file. The page closes its session when it leaves, and opens another at the same
commit if the server closed it to make room. Each view retains up to 32 recently used folder listings and reads blobs by object ID when it already has
the listing. When a folder ages out, a file can still be read from its path at the pinned revision. Text files above the current 256 KiB reply
budget and binary files get a note instead of text. These view ranges are for the pinned file projection. History identity remains with
`RevisionIndex`.

Native hosts can include `browse_session.hpp` and link `sub0canvas::io` for the same operations. A `sub0canvas::io::BrowseSession`
owns its Git reader, resolves the revision on open, and returns owned tree pages, file text and block ranges. Call it from one thread at a time.
The server answers the browser from it in [`query-1`](QUERY.md#10-the-git-backed-source).

Enable the optional CPM-pinned libgit2 1.9.4 build and run the browser walk as follows.

```sh
cmake --preset default -DSUB0CANVAS_USE_LIBGIT2=ON
cmake --build --preset default
SUB0CANVAS_WALK_REV=ea86888 SUB0CANVAS_WALK_MODES=cli,libgit2,prefetch,control GECKODRIVER=/path/to/geckodriver FIREFOX=/path/to/firefox node wasm/browser.mjs --walk
```

The benchmark opens `index.html?repo=`, checks that the root has painted, and drives the displayed folder, file and block-list buttons. It expands every
folder and clicks every committed regular file once. It selects every exposed block, forces layout after each, and samples a
paint every 64 blocks. Folder and file actions each wait for the next painted frame. An independent Git tree listing checks the exact set of
paths. The control repeats the same interactions with captured responses already in browser memory. It issues no browse requests during
the walk. Reports are written to `out/wasm/git-walk.json` with the pinned revision, raw samples, response sizes and subprocess counts.

A walk of this repository on 2026-12-07 (Linux, headless Firefox, CLI backend, shell viewer) covered 898 files, 161 folders and 4,636 blocks in
67 s: root painted at 81 ms, a file at 25 ms p50 and 52 ms p95, a block selection laid out at 7 ms p50 and 24 ms p95.

A bare repository is used only where no surrounding repository tracks its files: one committed inside a project is that project's content, and git would run
the commands its `config` names. A checkout (a folder holding `.git`) is never taken as bare, whatever files of a bare layout it commits at its root.

## The worktree view

`pin: "worktree"` (`index.html?repo=NAME&rev=worktree`) reads the working tree as it is, with `HEAD` under it. `app::WorktreeTip` is that as a document
source: the commits of `HEAD`, and what is not committed as one more revision, `worktree`, so a block keeps its identity through an uncommitted edit.

* What is in it is what `git status` reports: committed files with their uncommitted changes, and untracked files that are not ignored. An ignored file
  is not listed and cannot be read. A symbolic link and a nested repository are not documents.
* Each request reads `HEAD` and the status again, so a commit moves the view with it. It is one `git status`, limited to the file or folder the request
  names; only a listing of the root looks at the whole tree.
* `at` is `{"revisionId":<HEAD>,"worktree":true}`. A file that is not what `HEAD` holds carries `revisionId: "worktree"`, and a block reference into it
  names no commit. A `textId` is the content id of the bytes on disk; a listing names an unchanged file by its committed blob, which differs only where
  a checkout converts line endings.
* An uncommitted rename is a rename only when the bytes are the same and are no more than a file that can be shown; otherwise it is a deletion and an
  addition until it is committed.
* The page reads each folder and file once: reload it to see later changes (a file it edited itself is read again).
* When the server acts for someone (`--as`), a block's menu offers **Edit these lines** and the file **Edit file**. The change is shown for
  confirmation before it is made ([the edit command](QUERY.md#the-server-and-its-sessions); `src/commands.js`).

`sub0canvas snapshot --worktree` and the review commands' anchor placement read the same changes.

## Squad dogfood and workspace probe

Use the pinned Web Git browser against a named local repository. The walk resolves the alias through the same allowlist as the server and compares
the visited files and folders against the selected repository's Git tree. Put the report outside the checkout to retain the usual Canvas baseline.

```sh
SUB0CANVAS_REPOS="squad=/path/to/Sub0Squad" SUB0CANVAS_WALK_REPO=squad \
SUB0CANVAS_WALK_REV=8a66bd7 SUB0CANVAS_WALK_MODES=cli,control \
SUB0CANVAS_EXE=/path/to/build/sub0canvas SUB0CANVAS_WALK_REPORT=/path/to/squad-walk.json \
GECKODRIVER=/path/to/geckodriver FIREFOX=/path/to/firefox node wasm/browser.mjs --walk
```

Firefox 161 opened all 484 committed regular files in 45 folders and expanded 2,221 blocks at Squad `8a66bd7`. The CLI arm took 9.56 s, with
18 ms p95 file paint. The replay of the captured responses took 9.38 s with zero Git requests. These are single test runs and the walk waits for
display frames, so the duration includes those waits.

A headless composition probe used the same C++ browse sessions with separate commit pins for Squad and Canvas. The local Squad CMake cache listed ten
configured CPM packages. The CMake syntax tree at the Squad pin exposed seven direct `CPMAddPackage(NAME ...)` declarations. Its `Sub0Canvas` declaration at
`cmake/dependencies.cmake` lines 58–62 linked to the local Canvas override. Opening that mount issued one root-page request and one file request.
When closed it received zero requests. Each repository's `CMakeLists.txt` resolved with a distinct qualified address and content hash.
Repeating the pinned data projection produced the same data. This probe used committed inputs, so the Git pins describe the browsed files even when
the configured build uses a local working checkout.

The out-of-tree CMake probe fetched [Tree-sitter CMake v0.7.6](https://github.com/uyha/tree-sitter-cmake/tree/v0.7.6) through CPM. Its MIT-licensed
generated C parser and scanner parsed all ten committed Squad CMake files without an error. A focused case checked case-insensitive command
recognition and excluded comments and bracket strings from static package spans. The provider now serves both `CMakeLists.txt` and `.cmake` files.
Reconciliation of the ten Squad files added three definition identities, with none unplaced. The same files produced 13 command targets.
The Firefox re-run at the same pin expanded 2,237 targets in 9.55 s at the same 18 ms p95 file paint. Canvas's 19 CMake files carried one old identity
and added 15. The reconciliation held two old brace matches for review: embedded C++ in `cmake/protocol_reflection.cmake` and a
`cmake_parse_arguments` call in `tools/modules_read.cmake`.
Functions and macros carry persistent block identities. Commands of three or more lines carry a fold ID derived from their file, name and span.
The fold ID is stable for the same browse target and lets clients distinguish commands with the same name. It addresses a view row.
At the same pin the browse session exposes all seven declarations. From the Squad checkout,
`sub0canvas fold cmake/dependencies.cmake --open 'CPMAddPackage(Sub0Canvas)'` opens lines 58–62.
Dynamic command arguments can still be folded as source. The [F8 workspace surface](sessions/folding/08-workspace-surface.md) owns package resolution
and replacing the browse projection with the shared workspace rows.

### Repeatable headless workspace check

Run `test_workspace_browse` through CTest for the two-repository fixture. It tests two workspace roots, shared repository identity, duplicate paths,
qualified block selection, unresolved and cyclic dependencies, hidden mounts and a branch advance under an existing pin. Its ordered rows carry the
parent indices used by a tree. The headless test checks that traversal and the flat row order agree.

Run the same C++ composition against the actual configured Squad build:

```sh
cmake -DBUILD=/path/to/squad-build -DOUTPUT=/path/to/local/squad-cpm.tsv -P tools/export_cpm_sources.cmake
/path/to/canvas-build/test_workspace_browse --squad /path/to/Sub0Squad /path/to/Sub0Canvas /path/to/local/squad-cpm.tsv
```

The local TSV carries configured checkout paths. Keep it with the build. The test reads the pinned CMake source for declaration spans and requested refs,
then uses the inventory to bind an observed source to an explicitly supplied mount. With Squad at `8a66bd7`, the build reported 11 configured packages,
seven direct declarations and 79 visible rows. The closed Canvas mount made zero Git calls. Opening its root and one file made one listing call and one
text read. Real checkout paths stay out of the structured rows.

The workspace orders directories before files across the full immediate listing, with byte-wise name order in each group. It applies the cursor after
choosing that order. The wide fixture puts two folders after 129 file names in the ordinary browse order. Both folders appear first in the workspace's
first 128-entry page. The continuation reuses the same listing. Git browse clients can still request name-order pages.

The test materializes 131 immediate entries on the cold request and zero additional entries on the continuation. In a 15-round local Sub0Perf timing
lease with 8,194 immediate entries, CLI median time for the cold first page was 5.61 ms and libgit2 took 1.38 ms. Cached continuation medians were about
1–2 µs. Both backends materialized all 8,194 entries on the cold page and zero on the cached page, without reading file bodies. CLI made one Git
subprocess during the cold page. libgit2 stayed in process. F8 still needs a bound for cold, very wide directories.

The full Firefox dogfood walk at the same Squad pin expanded 2,237 targets in each arm. Both live arms listed 529 entries and recorded an 18 ms
p95 file paint. The Git CLI walk took 9.57 s with 1.74 ms median backend file service. libgit2 took 9.37 s with 0.16 ms median backend service.
The captured-response control took 9.38 s and performed zero directory or file reads. These are single walks that include display-frame waits.


## Native desktop viewer

![Native desktop viewer with query.cpp open and the selected block highlighted](screenshots/desktop-git.png)

The [walkthrough](screenshots/desktop-git-walk.gif) records the native viewer at Sub0Canvas commit `0994ada` (668 committed files).
It expands `lib/src`, shows the `pageSize` signature and source range in `query.cpp`, then selects the Architecture heading
in `docs/AUTHORING.md`. The capture uses the native renderer and libgit2.

The Qt 6 Widgets viewer links `sub0canvas::io` directly. It prefers libgit2 when enabled and available, and can use the Git CLI otherwise.
The status line shows the selected backend and the pinned commit. Reopen the ref to see a new tip. The viewer reads committed files.

The three panes resize independently via splitters. Expand folders using the arrow keys or the disclosure control. A folder with another
page shows **Load more…**, which responds to click or Enter. Select files with the arrow keys or mouse. Select a block to jump to its
line range or expand it to reveal its signature. **Ctrl+O** opens the repository picker. Binaries and files over 256 KiB show their status
and size in the source pane.

The [optional build](../README.md#optional-native-desktop-viewer) has no effect on headless builds. Run
`ctest --test-dir build/default -R '^test_desktop$'` after building with tests enabled. The smoke test exercises the Qt event loop offscreen,
including page boundaries, revision pinning, Unicode and CRLF source, rapid selection and reopen, and shutdown with a folder request queued.

## Python desktop viewer

The CMake Python target packages a pybind11 extension and a PySide6 app. The package's `BrowseSession` reads directly from the shared
C++ browse layer. Python values own their results and remain valid after the session closes. Calls that wait on Git release the GIL.
The API defaults to the Git CLI. The `auto` backend used by the app prefers libgit2 when available.

```python
from sub0canvas import BrowseSession, FileStatus

with BrowseSession(".", "HEAD", backend="auto") as session:
    for entry in session.tree().entries:
        print(entry.name, entry.folder)
    file = session.file("app/browse_session.cpp")
    if file.status == FileStatus.TEXT:
        print([(block.name, block.first, block.last) for block in file.blocks])
```

The Qt apps load the same stylesheet. The Python app offers a bundled read-only panel via `--block-details`. It demonstrates an
extension command, a dock panel and selection callbacks. Third-party script loading is tracked with [extension isolation](BACKLOG.md).

| Pinned Git feature | Web Git browser | C++ Qt | Python Qt |
|---|---|---|---|
| Open a pinned revision; expand folders and view committed source | Loopback server and named repositories | Local path or folder picker | Local path or folder picker |
| Child pages and bounded file reads | Pages fetched on expansion | **Load more…** for wide folders | **Load more…** for wide folders |
| Block navigation | Expand source preview inline | Jump to range; expand signature | Jump to range; expand signature |
| Typed API for scripts and notebooks | | | `sub0canvas.BrowseSession` |
| Optional block details panel | | | `--block-details` |

The layered Web bundle viewer has a separate workflow for history, anchors and layers. The Git browse tests cover the shared read
contract. The two Qt smoke tests exercise keyboard navigation, pinning, error states and paging with the app's event loop.

## Exhaustive walk baseline and optimization

Firefox 161 on Linux x86-64 walked all 655 regular files and 137 folders of Sub0Canvas at `ea86888`, checking 2,750 block expansions per arm.
These are sampled-paint runs. The walk time starts after the root has painted. File backend times measure from the local HTTP request
entering the worker queue to the reply. The browser painted each file and folder and sampled one paint per 64 block expansions.

| Mode | Walk | Backend file p50 / p95 | File paint p95 | Git subprocesses |
|---|---:|---:|---:|---:|
| Initial Git CLI | 14.06 s | 1.81 / 2.22 ms | 18 ms | 794 |
| Initial libgit2 | 13.90 s | 0.124 / 0.527 ms | 18 ms | 1 |
| Optimized Git CLI | 13.98 s | 1.78 / 2.18 ms | 18 ms | 794 |
| Optimized libgit2 | 14.06 s | 0.105 / 0.519 ms | 18 ms | 0 |
| Optimized libgit2 with one-file lookahead | 13.89 s | 0.094 / 0.522 ms | 18 ms | 0 |
| Captured responses, no backend requests | 13.89 s | — | 18 ms | 0 |

The bounded folder cache increased object-ID file reads from 436 to 643. Native revision resolution removed the remaining Git subprocess.
The non-prefetched libgit2 walk was 1.2% above its measured rendering control. The difference between the live arms was small relative to
frame timing variation. Keep lookahead opt-in. File and outline fetches already fit inside most of the display-frame interval on this machine.
Set `SUB0CANVAS_WALK_BLOCK_PAINT=1` to wait for a painted frame on every block expansion. The separate all-paint run visited the same 655 files
and 137 folders and painted all 2,750 expanded blocks. The best non-speculative libgit2 path took 59.106 s. The in-memory control took
59.017 s, an 89 ms gap across the entire walk (0.15%). Both recorded 18 ms at p95 for file opens and block paints. This establishes the
rendering floor for this interaction sequence and host. It does not settle JSON versus Wasm delivery for wider live views.

## Cross-frontend walk

The native C++, Python Qt and Web Git viewers were measured on Linux x86-64 using the same Sub0Canvas fixture (`ea86888`) and
libgit2. This build found **2,751 blocks** across the same 655 files and 137 folders. The Python API and the Web worker returned
the same file statuses, bytes, source text and block metadata across the entire fixture. The walk also checks the exact paths
against Git.

| Frontend | Walk | Folder p95 | File p95 | Block p95 |
|---|---:|---:|---:|---:|
| C++ Qt | 9.57 s | 3.49 ms | 7.01 ms | 3.57 ms |
| Python Qt | 11.30 s | 4.21 ms | 7.96 ms | 4.09 ms |
| Web with libgit2 | 59.18 s | 18 ms | 18 ms | 18 ms |
| Web with captured responses | 59.04 s | 18 ms | 18 ms | 18 ms |

The desktop rows measure completed software repaints of the affected Qt viewports. The Web rows wait for an animation frame
per action, including every block expansion. Compare C++ with Python within Qt, and live with captured responses within Web.
The browser took 35 ms to paint the root in the live arm, with 0.143 ms median and 0.580 ms p95 file request time inside its worker.
Repeat desktop runs were 9.56–9.57 s for C++ and 11.30–11.42 s for Python. Desktop response-replay controls and compositor
latency measurements remain follow-ups.

Build with both desktop options and tests enabled. After producing `out/wasm/git-walk.json` with `SUB0CANVAS_WALK_BLOCK_PAINT=1`,
the local tool checks and combines both desktop walks with that report.

```sh
cmake --build --preset default --target sub0canvas_desktop_walk
QT_QPA_PLATFORM=offscreen PYTHONPATH=build/default/python python3 tools/k0/qt-walk.py . ea86888 \
  --native build/default/sub0canvas_desktop_walk --web out/wasm/git-walk.json --out out/cross-frontend-walk.json
```

## libgit2 split

libgit2 stays: performant reading of local git clones is a goal for the canvas data source (owner, 2026-12-03; [DECISIONS.md](DECISIONS.md) 12).

The optional libgit2 backend opens SHA-1 repositories, resolves commits, and reads committed tree entries and blobs in process.
HTTPS, SSH and nanosecond worktree timestamps are disabled in this read-only build, and objects are not re-hashed as they are read. Bare repositories
can use the same API. The existing CLI remains the default and owns the working tree, review streams, scoped history and rename/copy detection. Git's scoped history can use commit-graph changed-path Bloom
filters. A replacement history walk needs its own parity and scaling result.
[libgit2 repository opening](https://libgit2.org/docs/reference/main/repository/git_repository_open_ext.html)
[libgit2 rename and copy options](https://libgit2.org/docs/reference/main/diff/git_diff_find_options.html)

### Both backends stay (2026-12-08)

Neither wins outright, so neither is removed (owner, 2026-12-08). Compare them with the project's own rows, which run the app's classes on each backend
over a repository they generate (`bench/bench_git.cpp`):

```sh
cmake --preset libgit2
```

```sh
cmake --build --preset libgit2 --target Sub0Canvas_Bench
```

```sh
build/libgit2/Sub0Canvas_Bench --filter "git "
```

The command line keeps one `git cat-file --batch` running per source for objects, folders and revision names (`app/git_reader.hpp`, A21); its first question
still costs a process of its own, so a command that asks once pays for one. The running one is ended after 2 s unused and after 10 s in any case, since it
holds the packs it has read and does not see a repository replaced under it.

Reading (Linux, GCC 15.2, repository in `/tmp`, microseconds; "direct" is a hand-written libgit2 call, for what the app asks the command line only):

| question | command line | libgit2 |
|---|---:|---:|
| resolve `HEAD` (a source's first question) | 1,030 | 91 |
| list a folder of a commit | 20 | 1.0 |
| read one file | 23 | 3.7 |
| read 100 files | 1,560 | 440 |
| status of one working-tree file | 1,600 | 163 direct |
| tips of three review streams | 1,250 | 40 direct |
| first-parent log of a folder, renames and copies | 2,720 | 2,890 direct |
| status of the whole working tree | 2,870 | 3,180 direct |

What keeps the command line, measured on 2026-12-08 with libgit2 1.9.4:

* It cannot open a reftable or SHA-256 repository, or read a sparse index; and it does not run filter drivers, so a clean file under one (Git LFS)
  reads as modified.
* On this repository itself, a whole-tree status took about twice as long and rename detection over a folder's history several times as long.
* `USE_NSEC=ON` does not build on Linux, which matters only once libgit2 answers `status`.

What would reopen it: libgit2 reading those formats, or the server needing a working-tree answer faster than a `git status` of one path.

The two object backends share the file and tree response contract and the block renderer. Tests verify raw bytes, unknown objects, pinned
revisions, and matching HTTP replies. The live walk exercises packed objects in this checkout. The unit fixture also covers loose objects.
Wider trees, partial clones, other object formats and
transport compression still need their own comparisons before a viewer default changes.
