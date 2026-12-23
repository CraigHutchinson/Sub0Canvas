# Changelog

Status: living. What changed, by version, for a reader who is not Sub0Squad. A version is a whole-product version (owner,
2026-12-12): one number for the library, the command line, the viewer, the MCP server and the Antigravity plugin, so
`CMakeLists.txt`, `package.json`, `antigravity/plugin.json`, the MCP server's `SERVER_VERSION` and its viewer `appInfo` all
carry it. The VS Code extension alpha keeps its own `0.1.0-alpha.1` until it is published. The v0.5.1–v0.6.2 headings below
record intermediate development milestones; **v0.6.4** is the latest published tag. A change is recorded as it lands
under "Unreleased" in [docs/INTEGRATION.md](docs/INTEGRATION.md). A production consumer pins a published tag;
development follows `main` ([docs/INTEGRATION.md](docs/INTEGRATION.md), "How Sub0Squad consumes the library").

## Unreleased

- The Codex plugin forwards `SUB0CANVAS_WORKSPACE_LOCKED` to its server, so a locked workspace stays locked there (it was dropped, and the server started unlocked).
- A write kept private because the item it concerns is private now says so (`"keptLocal":true`, and a line on stderr).
- **Sessions and claims.** A pending change of only the final newline or line endings now lands as written, or is refused and kept when the file changed since the pin (it was dropped). A pending read marks deletions and a final newline too. A view's record keeps its `writers` scope. Notes on a retired block return when it is revived.
- **Opening untrusted repositories.** A repository that commits the files of a bare layout at its root no longer has its committed `config` read by git. A claim book committed in a repository is no longer used. A scope root or body store with a link in it is refused. The desktop viewers show repository text in tooltips as text, and the worktree snapshot follows no linked folder.
- **Editing across languages.** The Go, Rust, Java, C#, Kotlin, Swift and Objective-C providers mark functions as whole-line editable, and the C and C++ check accepts a function that has leading doc comments. `canvas_edit_section` previously refused every C# edit and every edit of a documented C or C++ function. A table-driven test now edits a function, with and without a doc comment, in every outlined language.

## v0.6.4 (2026-12-14)

- **MCP server.** Default tool set is fold, zoom, edit_section and the new read-only `canvas_grep` (`SUB0CANVAS_MCP_TOOLS=core|default|all` selects another); tool text is about 40% smaller, which lowers the per-request schema floor. Spec headings with a signature match by leading identifier, an omitted `actor` reuses the session's last named actor, isolated views keep module imports, and Claude Code and Codex get text-compact responses by default.
- **JavaScript editing.** The JavaScript, TypeScript and TSX providers mark functions as whole-line editable, so `canvas_edit_section` no longer refuses every JavaScript target.

## v0.6.3 (2026-12-13)

- **MCP server.** Compact text mode (`compact=text`), `SUB0CANVAS_WORKSPACE` default workspace resolution, wildcard `*#TARGET` cross-file open, doc-claim filtering, and `F18` hint (`a65ed8c`, `acab30c`, `4ecbc28`).
- **Release & documentation alignment.** Whole-product version aligned to `0.6.3` across CMake, npm, Antigravity plugin, and MCP server; synchronized `RESUME.md`, `INTEGRATION.md`, and `sessions/canvas-front-door.md` with Sub0Squad Front Door F1–F5 adoption.

## v0.6.2 (2026-12-11)

- **MCP server.** Isolated virtual folding, and a compact `edit_section` default.

## v0.6.1 (2026-12-11)

- **MCP server.** A `canvas_batch` script AST sandbox, and F11 quote recovery.

## v0.6.0 (2026-12-11)

- **MCP server.** Multi-action `canvas_batch` (ordered fold/zoom/grep/ls/read_near/edit/append operations in one call), the
  `grep`, `ls`, `append` and `read_near` operations, and `returnFold`.

## v0.5.3 (2026-12-11)

- **MCP server.** Parameter alias normalization, and `Class.method` auto-indent.

## v0.5.2 (2026-12-11)

- **MCP server.** A `lines[]` edit mode, and fail-fast refusal of unknown fold keys.

## v0.5.1 (2026-12-11)

The first whole-product version after v0.5.0, so it carries everything that landed on `main` between the two: the library
entries below, rotated entry for entry from INTEGRATION's former "Unreleased / since v0.5.0" (21 breaking, 18 additive;
that section was unchanged between this version's commit and v0.6.2, so no entry is assigned to a later version on
guesswork), and the MCP and VS Code work, which that section never recorded. A consumer taking v0.5.1 from v0.5.0 changes
what the breaking entries say; nothing is kept for compatibility.

### MCP server, Antigravity plugin and VS Code extension (new in v0.5.1)

- **Antigravity plugin and MCP server (new).** `antigravity/`: a zero-dependency Python 3 stdio MCP server
  (`bin/sub0canvas_mcp.py`, backed by the `sub0canvas` command line) with the tools `canvas_fold` (a file or a
  workspace-relative directory, under a byte/token budget header), `canvas_zoom` (a symbol or heading target, with
  self-correcting hints when it does not match), `canvas_edit_section` (concurrent section editing under a per-file lock,
  spans re-resolved live, a syntax check before the atomic write, actor attribution) and `canvas_info`; an MCP App fold
  viewer (`ui://sub0canvas/viewer.html`); and the `sub0canvas-folding` skill. The read tools declare `readOnlyHint`
  annotations. `fold --root` no longer looks for `.git` above the root.
- **Section claims.** `canvas_zoom` with an actor and a target tracks an active per-section claim; `canvas_fold` headers
  name the active claims, zooming into another actor's section carries a notice, and an encroaching `canvas_edit_section`
  write is refused naming the claim holder (released on a successful edit unless `keepClaim` is set). The claim and lock
  files are cross-platform.
- **Hardening.** MCP schemas, absolute paths, batching and error hints hardened; `SUB0CANVAS_BUILD_CLI` exposed in CMake,
  with release-gate CTests for the MCP server.
- **VS Code extension alpha (new).** `vscode-extension/` packages and installs locally at `0.1.0-alpha.1`, with the project
  icon and banner (canonical images under `docs/branding/`); publishing to Open VSX is parked on the namespace claim
  ([docs/BACKLOG.md](docs/BACKLOG.md)).

### Breaking

- **Config that does not parse.** `.sub0canvas/config.json` that is not a JSON object is now an unusable setting (`snapshot` and `history` fail on
  it); it was read as no setting.
- **Saved-view catalog (Folding Lab only).** New module `catalog` (`view_catalog.hpp`); `serve --views DIR [--vouched yes]` answers `saved-view-1`.
  `tools/view-catalog.mjs` is gone, catalog revisions are 40-digit content ids, and a catalog written before is not read.
- **Block ids (2026-12-08, breaking for stored ids).** `snapshot` and `history` seed new block ids with the commit (`kStartRevision` where a replay
  starts), so ids differ from those given before; the anchor resolver re-finds a review anchor by revision and line.
  A retired id returns to another file only with a similar body.
- **Event provider pins (breaking).** A `canvas-event-provider-1` pin is now the base64url of the cut, for live and archived sources alike; the JSON
  pin an archive offered before no longer opens. `changes`, `state`, `document` and `transcript` take `pin`; the last page of `changes` carries the
  pin of its cut. `ScopedLayerProjection` is unchanged. JavaScript: `pinnedProvider(provider, pin)`.
- **Presence (breaking, viewer's repository source).** `peers()` answers `{peers, problem}` (it answered the array), `problem` being why the review
  log's claims could not be read.
- **Sessions: pins name texts.** `Pin` is now `{texts: path -> {textId, revision}}`; `base`, `overrides`, `sealed` and `revisionOf` are gone
  (`revisionAtPin`, `pin.texts`). A `view.put@1` record written before is not read as it was; sessions had no host, so none should exist.
- **Terminal and viewer division (2026-12-09, breaking).** `fold --request` and the session `fold` op: a document in `documents` must carry its `text`
  again, and a request holds at most 512 of them. To fold a repository, send the root with a `view`, or run `sub0canvas fold DIR [--rev REV]`; a
  project fold reads at most `FoldProjectPolicy::maxRead` files (512) and says how many it left, at their names. Added: `sub0canvas fold DIR`,
  `--rev`, and a root fold over a view ([DECISIONS §14](docs/DECISIONS.md#14-the-terminal-is-the-product)).
- **Edit and search performance (2026-12-09, breaking for stored spans).** A block's `first` now includes the comment lines directly above its
  declaration (S73, owner 2026-12-09); a change to such a comment is now an edit of its block, so regenerate recorded layers holding spans
  (`mock_squad <scenarios> <mock> --update`).
- **Module split (2026-11-30, breaking for linking/headers).** No function, type or behaviour is removed; output is byte for byte the same.
  `sub0canvas::sub0canvas` is now an interface target over one static target per module ([MODULES.md](docs/MODULES.md)); code that took the library file
  itself or set compile options on the target must name the modules. `store.hpp`, `claims.hpp`, `revision_index.hpp`, `anchor.hpp`, `resolver.hpp` and
  `view.hpp` no longer bring in `doc_layers.hpp`. New headers: `block_index.hpp`, `layer.hpp`, `block_row.hpp`, `native_block_reader.hpp`.
- **Agent review (2026-12-01, behaviour change).** Acknowledgement is per writer ([AGENT_REVIEW.md](docs/AGENT_REVIEW.md) §6): a new acknowledgement is a
  `sub.ack@2` event carrying a frontier; `Subscription` gained `seen` and `covers(event)`; an event arriving late from another writer is now
  delivered. A consumer that compared event bytes, or read `cursor` as "how far this subscription has read", changes.
- **Reply framing (2026-12-03, BREAKING behaviour).** A plain `=== FILE:` block must be the last block and end with `=== END FILE ===`; several files,
  or protocol lines inside a file, need `UNTIL <token>` or `BYTES <n>`. A malformed reply is refused before any write, partial mode included, and
  `SEARCH` is no longer read inside a `FILE` body. ([DECISIONS](docs/DECISIONS.md), "Reply framing and whole-file writes".) Region and block claims exclude
  each other by source nesting; bind a region claim with `bindClaimRegions` before taking it.
  A consumer's prompts must teach these forms.
- **Concurrent server (2026-12-08, breaking for a caller of `app::GitSource::commands()`).** Nothing is recorded until `keepCommands()`.
- **Review placement and the local server (2026-12-07, breaking).** `sub0canvas browse` and the local server's `/browse` and `/fold` routes are gone;
  `sub0canvas serve --repo NAME=DIR` answers [`session-1` and `query-1`](docs/QUERY.md#the-server-and-its-sessions) on standard input, and over HTTP at
  `POST /rpc` — a folding request is `session-1` `fold`, its answer in `result`. `sub0canvas scope provider` is `sub0canvas serve --archive DIR` or
  `--live ROOT`, and the server's `/event-provider/archive` and `/live` are `POST /rpc` with `source` in the request; the `SUB0CANVAS_*` variables are
  arguments (`npm run serve -- --live ROOT`), and the single `--snapshot` bundle of the live provider is gone (publish with `scope publish-source`,
  serve with `--source-scope`). The local server's `/snapshot` and `/snapshot/repos` are gone; `sub0canvas snapshot` writes the same bundle. The HTTP
  provider's `command` operation is removed, and `/fold-lab`, `/rpc`, `/outline` and `/snapshot` refuse a request from another origin.
  `git-browser.html` is gone; use `index.html?repo=NAME[&rev=REV]`. `src/fold-lab-rows.mjs` and `src/fold-lab-actions.mjs` are one classic script,
  `src/fold-model.js`. `anchor.hpp` no longer includes `layer.hpp`, `view.hpp` no longer includes `anchor.hpp` and `session.hpp` no longer includes
  `resolver.hpp` — include what you use.
  A page that offers editing loads `src/commands.js` before `src/view.js`.
- **Content-derived languages (2026-12-07, breaking).** `Languages::setFallback` is removed; a file no provider serves has no code blocks and
  `Outline::support` is `none`. `Languages::detect(path, text)` takes the file's text, not its first line, and may name another language than the
  extension does ([spec](docs/clean/block-discovery/spec.md) §3). JavaScript, HTML, CSS and Markdown are outlined by tree-sitter
  (`treesitter-javascript@1`, `-html@1`, `-css@1`, `-markdown@1`); JavaScript names are qualified (`Engine.start`), and code inside a string is no
  longer a block. `Outline` gains `support` and `embedded`.
- **Qualified names and coverage (2026-12-07, breaking).** `treesitter-c@2`, `-cpp@2`, `-python@4` and `-cmake@2`: operators are written without inner
  spaces (`operator()`), function template arguments are dropped (`f`, not `f<int>`), nested Python functions keep every scope (`outer.inner.deep`), a
  macro that defines is named by its call (`TEST(Suite,Name)`), a CMake target command by its target (`add_library(core)`) and a C++ access section is
  `A::public`. A stored name or a `SYMBOL` request using an old spelling no longer matches; identities carry through the signature (R-BLK-10).
  Addresses split Python and JavaScript names on `.` as they split C++ names on `::`.
- **Viewer declarations (breaking).** Entries in `extension-1.views` use `schema: "view-spec-1"`; move the former display `title` to `label`, and the
  optional `title` now selects the field that heads each list row.
- **Every brace language on tree-sitter (2026-12-07, breaking).** `bracesProvider` and `braces@5` are removed; a consumer that registered it for a
  language of its own writes its own provider or uses a grammar's. TypeScript, TSX, Go, Rust, Java, C#, Kotlin, Swift and Objective-C are outlined by
  `treesitter-typescript@1`, `-tsx@1`, `-go@1`, `-rust@1`, `-java@1`, `-csharp@1`, `-kotlin@1`, `-swift@1` and `-objc@1`
  ([spec](docs/clean/block-discovery/spec.md) S31); qualified names change to the language's own (`Parser.Term`, not `Parser::Term`, for a Go method).
  `.tsx` is the language `tsx`, not `typescript`; `.mts`, `.cts` and `.kts` are now recognised. The library links eight more grammars: about 22 MB
  more code.
- **One reading of names and markers (2026-12-07, behaviour change).** A `SYMBOL` edit finds its function as a `READ` does: the address a view prints
  (`Parser/term`, `term@12`) and any end of a qualified name work, where an address used to add a second copy of the function. New public
  `symbolTargets(outline, path, symbol)`; use it in place of `foldRegionsFor` with `matchingFoldRegions`. A new C++ `SYMBOL` goes inside the namespace
  the file ends with (only `main` and `std` may follow it), and a skeleton for a language it has no placeholder for is refused. A region marker is
  text when the grammar reads it as part of a string or comment; when an edit also changes a file's language or reader, a block whose declaration line
  is still written is held unplaced instead of retired (`BlockIndex::unplaced(id)`).
- **The old readers are removed (2026-12-08, breaking).** `isPythonPath(path)` is removed: use `defaultLanguages().detect(path, text) == "python"`.
  `endsInsideBlock(text)` is `endsInsideBlock(path, text)`, false for Python. `matchingFoldRegions` is removed: use `symbolTargets(outline, path,
  symbol)` over the outline of `defaultLanguages().outline(path, text, OutlineDetail::foldTargets)`, nested in its marker regions with
  `nestInMarkerRegions`.
- **Presence reader and edit line endings (2026-12-08, breaking).** `app/review_host.hpp`: `liveClaimsOf` is gone; keep a `ClaimReader` and ask it.
  `Canvas::apply`: a line an edit adds takes the ending of the file's text at that place, so a CRLF file stays CRLF; it used to get LF.
- **Git is started without a shell (2026-12-08, breaking).** `app/git_source.hpp`: `runGit` takes the arguments as a list and the input as bytes, not
  a command string and a file; `pathspecArgs` returns a list; `shellSafe` is gone; `revisionName` says whether git can be given a revision;
  `app/temp_file.hpp` is gone. `app/cli_util.hpp`: `requireSafe` is now `requireValue` and `requireRevision`; `app/worktree_tip.hpp`:
  `worktreeChanges` takes the pathspec as a list. Names and revisions holding `$`, quotes, `;`, `&` and the like are no longer refused; a revision
  starting with `-` is. `app/process.hpp` is gone: git is started with Sub0Platform's runner, whose ref is now `main`. A `GitSource` keeps a `git
  cat-file --batch` running from its second question, until it has gone 2 s unused or is 10 s old.
  A consumer that pins its own Sub0Platform needs `main`. `GitSource::commands()` joins arguments with spaces, without quotes.

### Additive and behaviour changes

- **Python outlining.** Pinned tree-sitter grammar through `defaultLanguages()`; the removed `indentProvider()` and standalone tree-sitter provider
  target were C++ API breaks — use the language registry and path-based fold/read entry points.
- **Identity policy (additive).** `IdentityPolicy`, `OutlineProvider::identityKinds`, `identityOutline`, `BlockIndex::setIdentityPolicy`,
  `parseIdentityPolicy`, `identityPolicyJson` and related accessors; nothing changes for a document that sets no policy.
- **Presence (additive).** `presence.hpp` (`PresenceTable`), `liveClaims`, `kPresenceKind`, `isEphemeral`; `Store::append`/`merge` drop an ephemeral
  event (`presence@1`) without counting it.
- **Sessions (additive).** `Position` holds the store `Frontier` it saw; `anchorRevision` is the content id of the pinned texts; the replies module
  depends on `content`.
- **Terminal and viewer division (2026-12-09, additive).** Fold labels name what they hold (FOLDING.md 4.2); fold targets now include C++ aliases and
  `typedef`s, Python module assignments and top-level JavaScript constants; a folder asked for by name lists each file where it showed a run. Added:
  `OutlineNode::members` and `OutlineMember`.
- **Edit and search performance (2026-12-09, additive).** `IdentityPolicy::docCommentsOutside`, `OutlinerReconciliation::docCommentsTo`,
  `identityDocComments` in snapshots; `DocumentConfig::contentLanguages` (`"off"` / `"extensionless"`); `BlockIndex::update(span<const FileUpdate>)`
  for multi-file changes; `SnapshotSpec::hunkCounts` is now a struct; `planEdit` takes `Canvas&`; `Canvas::replaceText` takes text by value;
  `DocumentEditor` is move-only and keeps what it has read; the block index splits tokens on ASCII letters, digits and `_` whatever the locale.
  `SnapshotSpec::hunkCounts` is `HunkCounts {total, outside, unshown}`, no longer a pair, and a caller of `planEdit` holding a const canvas
  copies it itself.
- **Edit and search performance (2026-12-09, behaviour).** Changed lines are found for paths git quotes and whatever the user's diff settings; a merge
  chain of any length resolves; a provider with neither `changes` nor `live` is asked again, ever less often, until it has answered once.
- **Agent review (2026-12-01, additive).** `Store::putItem`, `Store::frontier`, `Store::frontierUpTo`, `Store::writer`, `Frontier`,
  `subscriptionQueryJson`, `parseSubscriptionQuery`, `sourceAnchorJson`, `parseSourceAnchor`, the `review-1` handler and the `envelope` and `commands`
  modules; the command line gained `sub0canvas review`, and `sub0canvas_io` now links Sub0Platform.
- **One-line definitions (2026-12-01, behaviour change).** `braces@4`: a function written on one line is a block whether or not its line holds a `;`,
  so a file that has one gains a block and an identity. Not yet: a one-line constructor with a member initialiser list and no `;`
  ([DECISIONS](docs/DECISIONS.md) §9). No public symbol changes.
- **Concurrent server (2026-12-08, additive).** `serve --workers N` and `serve_loop.hpp` (`serveLoop`) answer requests beside a slow one, each tagged
  with its number ([QUERY.md](docs/QUERY.md#order-of-answers)); `ServeHost::laneOf` says what a request must not run beside. Tree-sitter parsers are pooled
  and the last parsed texts are shared by every thread.
- **C and C++ outlined by tree-sitter (2026-12-07, behaviour change).** C and C++ files are outlined by `treesitter-c@1` and `treesitter-cpp@1` in
  place of `braces@5`, and `.h` is read as C++. Qualified names carry namespaces and classes (`demo::Engine::run`); leaf names are unchanged, so
  `SYMBOL run` still resolves. `index.outliners` records the new providers, and an index reconciles identities on the next update (R-BLK-10). No
  public symbol changes. ([spec](docs/clean/block-discovery/spec.md) S28)
- **Review placement and the local server (2026-12-07, additive).** `ReviewCommands::placeWith` and `AnchorPlacer`: with a placer, `review-1` `inbox`
  and `list` report `at` where the anchored text is now and add `placement` to a detailed item. `serve --as ACTOR [--doc NAME]` takes `session-1`
  `commands`, `prepare` and `edit` and routes `review-1` through a view; the browse provider gains `commands`, `prepare` and `run`. `view.open` takes
  `pin: "worktree"`; `BrowseFile` gains `textId`; `review-1` `inbox` and `list` on the command line place anchors in the working tree, not at `HEAD`.
  `layoutGraph`'s width lost one trailing column gap. The typed `BrowseSession` API only gained members (`BrowseEntry::oid`, `entries`, `fileAt`,
  `kMaxFileBytes`). `command_gate.hpp` (`CommandGate`, `command.receipt@1`, `registerCommandReducers`); a `canvas.edit@1` record no longer carries
  `requestId` or `requestDigest`. `SubscriptionQuery::writers` selects the events one actor made. `treesitter-markdown@2`: a heading inside a quote or
  a list item no longer opens a section. `mount()` gains a `repository` option and a `settled()` method, and `S0CanvasProviders` gains
  `createBrowseProvider`. `completeCutFileFor` takes a function of a class or namespace the cut never reached together with that holder.
  `sub0canvas_io`'s Git readers answer `absent`, not `unknown`, for a path the revision does not have. A page that mounts the shell over a repository
  source with `fold` loads `src/fold-model.js` before `src/view.js`; `fold` is now asked for `structure` and the reader's `requests`, and answers as
  `sub0canvas fold --request` does.
- **Qualified names and coverage (2026-12-07, additive).** `BlockIndex::outlinerOf`, `Coverage`, `countCoverage`, `coverageJson`,
  `FoldStructure::support`, the `coverage` query and command, and `support` and `index.coverage` in documents
  ([LAYERED_DOCUMENT.md](docs/LAYERED_DOCUMENT.md)).
- **Block references (2026-12-07, additive).** `foldScopes`, `blockTarget`, `blockReference` (`outline.hpp`) and `io::BrowseBlock::reference`. A name
  holding `@` is no longer matched by the text before it.
- **CMake control blocks (2026-12-07).** `treesitter-cmake@3`: `if`, `foreach`, `while` and `block` of three lines or more are fold targets of kind
  `control`, named by their opening command; they are never identity blocks and open no scope. In a fold view, the lines between a container's blocks
  are labelled with the container alone.
- **Shells and data files (2026-12-07, additive).** Bash and PowerShell are outlined by `treesitter-bash@1` and `-powershell@1` (functions and class
  methods are blocks), and YAML, TOML and XML by `treesitter-yaml@1`, `-toml@1` and `-xml@1` (fold targets only)
  ([spec](docs/clean/block-discovery/spec.md) S33, S34). A `#!/bin/sh` or `bash` file with no extension is Bash. Five more grammars link, about 2.5 MB.
- **Declared and used names (2026-12-08, additive).** `sub0canvas/names.hpp` with `declarationsOf(path, text)` and `usesOf(path, text, name)`
  (R-BLK-13 and 14), the commands `sub0canvas declared` and `sub0canvas uses`, and `OutlineProvider::names`. Fixed with it: a `SYMBOL` edit of a
  function whose body is an expression replaces it instead of adding a second copy; a JavaScript object nested in another qualifies its methods; an
  outline's `signature` is the first 512 bytes of its line, so a minified file reads in linear time.
- **Stream guards that keep their place (2026-12-08, additive).** `RunawayGuard` and `EditOverrunGuard` (`turn_control.hpp`) take each streamed piece
  once and answer what `detectRunaway` and `detectEditOverrun` answer for everything taken; a caller that runs those functions on the growing reply
  pays the square of its length.

## v0.5.0

A breaking tag. What a consumer changes when taking it: [docs/INTEGRATION.md](docs/INTEGRATION.md),
"v0.5.0 breaking (what Sub0Squad changes when it takes the next tag)" — the `std::expected` reply API, item keys,
the GCC 14 floor, the snapshot format, and the removed symbols and options listed there.

## v0.4.0 and earlier

No changelog was kept. The tags hold the documents as they were ([docs/DECISIONS.md](docs/DECISIONS.md) says the same
of v0.3.0 and v0.4.0); `git log` between tags is the record.
