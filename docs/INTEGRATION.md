# Integration with Sub0Squad: an iterative, parallel proving loop

Status: in force (2026-11-18). The process every change the squad consumes follows.

Sub0Squad ([github.com/CraigHutchinson/Sub0Squad](https://github.com/CraigHutchinson/Sub0Squad)) is this library's first and most demanding consumer.
It is where a change meets real models and real agent loops. But it is **not** where a change is first proved: every change is proved here first, by
the ladder in [TESTING.md](TESTING.md), and only then integrated, one iteration at a time, as the Sub0Squad side of it.

## How Sub0Squad consumes the library

* `cmake/dependencies.cmake` follows `main` during development (owner, 2026-12-02): `CPMAddPackage(NAME Sub0Canvas GIT_REPOSITORY https://github.com/CraigHutchinson/Sub0Canvas.git GIT_TAG main NO_CACHE TRUE)`. A production release pins a tag.
* **Which revision is built.** On the owner's machine `CPM_Sub0Canvas_SOURCE` names a sibling checkout, which beats the ref: a change here is used by the next build there with no tag or push. CI has no checkout and fetches `main`, so **push the library before the consumer change that needs it**, and expect a breaking `main` to turn the consumer's CI red until its half is pushed. This repository's own dependencies: AGENTS.md "Dependencies".
* `include/sub0squad/{outline,edits,canvas,doc_layers}.hpp` are forwarding headers (`using namespace sub0canvas`), so squad code is unchanged.
* What stays in Sub0Squad: the canvas loop (`src/canvas_agent.cpp`: `layeredVerdict`, READ ISSUE, the `SUB0SQUAD_ISSUE_LAYER` and
  `SUB0SQUAD_ISSUE_INLINE` switches, `layers/turn-N.json` per turn), the shim that passes those switches to jobs (`src/shim.cpp`), the gate's
  `failures.txt` (`src/harness_common.cpp`), and the tests `test_canvas_agent` and `test_blocks` (whose recorded replies in `tests/data/replies`
  exercise the edits code).
* A local build cannot show what CI will fetch: after pushing the consumer, read its CI run.
* The migration plan, phase by phase, lives with the consumer: its [canvas-backbone-adoption brief](https://github.com/CraigHutchinson/Sub0Squad/blob/main/docs/sessions/canvas-backbone-adoption.md).

## One iteration

1. **Here: build and prove.** Make the change on a branch or on `main` (the owner's single-maintainer flow), climb the rungs its kind requires
   (TESTING.md, the last table), and update the design doc it touches. Commit as you go.
2. **Here: push.** The full tier and a version tag are for a release (owner-run); an ordinary iteration needs neither.
3. **Sub0Squad: the squad side** (an adapter, the loop's use of a new API, a switch to measure it), with tests, pushed after this repository.
4. **Sub0Squad: prove it there.** Locally: `test_blocks`, `test_canvas_agent` and the full suite. When what a model sees changes: a tier 0 A/B with an
   off arm, 5 runs per arm or more (Sub0Squad `validation/tiers/run_t0.sh`, `gate_t0.py`). Write the result into Sub0Squad's `docs/LAYERED_DOCUMENT.md`,
   every regression named.
5. **Keep or revert** as the squad's evidence supports. A regression found at step 4 goes back to step 1 here, as a new iteration.

**Parallel work.** Iterations that touch different parts proceed in parallel; where the owner's standing rules ask for a pull request, one per iteration.

**The PRs are also test data (dogfooding).** The GitHub project view (BACKBONE.md G2) is first validated on real pull requests with review
comments: this repository's and Sub0Squad's integration PRs. Write integration PRs with that in mind: real review comments on real lines, kept, not
squashed away, and links between the PR, the tag and the doc section that records its evidence.

## Which iteration needs what

| change here | Sub0Squad PR? | evidence there |
|---|---|---|
| rendering a model sees | yes | tier 0 A/B, 5+ runs per arm, an off arm |
| identity rules or thresholds | yes | full suite; an A/B if issues move between blocks |
| index internals, no behaviour change | no change needed | full suite; golden files byte-identical |
| format additions (B0) | yes (the producer writes the new fields) | full suite; the viewer opens a real attempt |
| store, events, subscriptions, claims (B1-B3) | yes, each behind an option, off by default | full suite with the option on; byte-identical verdicts (B2) |
| git or GitHub adapters (G1-G5), scale (S0-S4) | not until the squad consumes them | none |

## Coordination

* The tier 0 engine (a local 35B behind llama-server on `127.0.0.1:8092`) is shared between sessions. Never restart or retune it, and never start a
  second server on its port. Coordinate A/B runs with whoever owns it.
* Run long A/Bs from a dedicated git worktree of Sub0Squad, so other sessions' rebuilds cannot replace the program mid-run.
* Owner's standing rules apply in both repositories: ask before downloads, installs or credentials,
  commit as you go, push and merge done work, never force-push or skip hooks.

## Unreleased / since v0.5.0

Changes landed on `main` since the v0.5.0 tag, not yet taken by Sub0Squad. When a tag is cut, the breaking entries move under that tag's own heading
in [CHANGELOG.md](../CHANGELOG.md) and the rest become one-line entries there; nothing is kept for compatibility after the tag.

### Breaking, not yet taken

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
  `--rev`, and a root fold over a view ([DECISIONS §14](DECISIONS.md#14-the-terminal-is-the-product)).
- **Edit and search performance (2026-12-09, breaking for stored spans).** A block's `first` now includes the comment lines directly above its
  declaration (S73, owner 2026-12-09); a change to such a comment is now an edit of its block, so regenerate recorded layers holding spans
  (`mock_squad <scenarios> <mock> --update`).
- **Module split (2026-11-30, breaking for linking/headers).** No function, type or behaviour is removed; output is byte for byte the same.
  `sub0canvas::sub0canvas` is now an interface target over one static target per module ([MODULES.md](MODULES.md)); code that took the library file
  itself or set compile options on the target must name the modules. `store.hpp`, `claims.hpp`, `revision_index.hpp`, `anchor.hpp`, `resolver.hpp` and
  `view.hpp` no longer bring in `doc_layers.hpp`. New headers: `block_index.hpp`, `layer.hpp`, `block_row.hpp`, `native_block_reader.hpp`.
- **Agent review (2026-12-01, behaviour change).** Acknowledgement is per writer ([AGENT_REVIEW.md](AGENT_REVIEW.md) §6): a new acknowledgement is a
  `sub.ack@2` event carrying a frontier; `Subscription` gained `seen` and `covers(event)`; an event arriving late from another writer is now
  delivered. A consumer that compared event bytes, or read `cursor` as "how far this subscription has read", changes.
- **Reply framing (2026-12-03, BREAKING behaviour).** A plain `=== FILE:` block must be the last block and end with `=== END FILE ===`; several files,
  or protocol lines inside a file, need `UNTIL <token>` or `BYTES <n>`. A malformed reply is refused before any write, partial mode included, and
  `SEARCH` is no longer read inside a `FILE` body. ([DECISIONS](DECISIONS.md), "Reply framing and whole-file writes".) Region and block claims exclude
  each other by source nesting; bind a region claim with `bindClaimRegions` before taking it.
  A consumer's prompts must teach these forms.
- **Concurrent server (2026-12-08, breaking for a caller of `app::GitSource::commands()`).** Nothing is recorded until `keepCommands()`.
- **Review placement and the local server (2026-12-07, breaking).** `sub0canvas browse` and the local server's `/browse` and `/fold` routes are gone;
  `sub0canvas serve --repo NAME=DIR` answers [`session-1` and `query-1`](QUERY.md#the-server-and-its-sessions) on standard input, and over HTTP at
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
  extension does ([spec](clean/block-discovery/spec.md) §3). JavaScript, HTML, CSS and Markdown are outlined by tree-sitter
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
  ([spec](clean/block-discovery/spec.md) S31); qualified names change to the language's own (`Parser.Term`, not `Parser::Term`, for a Go method).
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

- **Outline line ownership.** `OutlineNode` and `FoldScope` expose `wholeLines`, and structured fold scopes may carry `wholeLines: true` when the provider certifies both boundary lines. Recompile consumers of these public structures; absent or false means the span is not certified for whole-line replacement.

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
  ([DECISIONS](DECISIONS.md) §9). No public symbol changes.
- **Concurrent server (2026-12-08, additive).** `serve --workers N` and `serve_loop.hpp` (`serveLoop`) answer requests beside a slow one, each tagged
  with its number ([QUERY.md](QUERY.md#order-of-answers)); `ServeHost::laneOf` says what a request must not run beside. Tree-sitter parsers are pooled
  and the last parsed texts are shared by every thread.
- **C and C++ outlined by tree-sitter (2026-12-07, behaviour change).** C and C++ files are outlined by `treesitter-c@1` and `treesitter-cpp@1` in
  place of `braces@5`, and `.h` is read as C++. Qualified names carry namespaces and classes (`demo::Engine::run`); leaf names are unchanged, so
  `SYMBOL run` still resolves. `index.outliners` records the new providers, and an index reconciles identities on the next update (R-BLK-10). No
  public symbol changes. ([spec](clean/block-discovery/spec.md) S28)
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
  ([LAYERED_DOCUMENT.md](LAYERED_DOCUMENT.md)).
- **Block references (2026-12-07, additive).** `foldScopes`, `blockTarget`, `blockReference` (`outline.hpp`) and `io::BrowseBlock::reference`. A name
  holding `@` is no longer matched by the text before it.
- **CMake control blocks (2026-12-07).** `treesitter-cmake@3`: `if`, `foreach`, `while` and `block` of three lines or more are fold targets of kind
  `control`, named by their opening command; they are never identity blocks and open no scope. In a fold view, the lines between a container's blocks
  are labelled with the container alone.
- **Shells and data files (2026-12-07, additive).** Bash and PowerShell are outlined by `treesitter-bash@1` and `-powershell@1` (functions and class
  methods are blocks), and YAML, TOML and XML by `treesitter-yaml@1`, `-toml@1` and `-xml@1` (fold targets only)
  ([spec](clean/block-discovery/spec.md) S33, S34). A `#!/bin/sh` or `bash` file with no extension is Bash. Five more grammars link, about 2.5 MB.
- **Declared and used names (2026-12-08, additive).** `sub0canvas/names.hpp` with `declarationsOf(path, text)` and `usesOf(path, text, name)`
  (R-BLK-13 and 14), the commands `sub0canvas declared` and `sub0canvas uses`, and `OutlineProvider::names`. Fixed with it: a `SYMBOL` edit of a
  function whose body is an expression replaces it instead of adding a second copy; a JavaScript object nested in another qualifies its methods; an
  outline's `signature` is the first 512 bytes of its line, so a minified file reads in linear time.
- **Stream guards that keep their place (2026-12-08, additive).** `RunawayGuard` and `EditOverrunGuard` (`turn_control.hpp`) take each streamed piece
  once and answer what `detectRunaway` and `detectEditOverrun` answer for everything taken; a caller that runs those functions on the growing reply
  pays the square of its length.
- **CLI counts read whole (2026-12-12, behaviour).** `snapshot --history`/`--max-files`/`--max-file-bytes` and `history --max`/`--checkpoint` refuse a
  value that is not a whole non-negative number (`abc`, `8abc`, `-1`) with exit 2; they terminated on junk, read `8abc` as 8, and wrapped `-1`. No
  public symbol changes.

## v0.5.0 breaking (what Sub0Squad changes when it takes the next tag)

v0.5.0 is a breaking tag for Sub0Squad. This is what changed since v0.4.0; Sub0Squad pinned v0.3.0 when it was tagged, so taking it also took v0.4.0's changes. After v0.5.0, every removed or changed public symbol is listed under the "Unreleased / since v0.5.0" section, in the change that makes it; nothing is kept for compatibility.

* **`[[nodiscard]]` on the public value-returning API (C++23 adoption B1/B2, 2026-11-24)**: `expireDue`, `emitBlockCarries`, `emitBlockCarry`, `addNote`, `registerSubscriptionReducers`, `registerViewReducers`, `QueryDocument::addRevision`,
  `StoreState::{create, addLink, removeLink}`, `ReducerRegistry::add`, `Store::{append, emit, putLayer, matches}` and `Workspace::sweep` now warn when the result is dropped, so a consumer built with `-Werror` fails until it uses the result or writes `(void)`.
  Sub0Squad's copy of the loop is the likely place (`(void)registerViewReducers(...)`, `(void)store.emit(...)`); a behaviour change there is none.
* **BREAKING: `std::expected` in place of `std::optional` plus an out-parameter (C++23 adoption D2, 2026-11-24)**: `applyEdits` (edits.hpp) was
  `std::optional<std::map<std::string, std::string>> applyEdits(const std::string& reply, std::map<std::string, std::string> files, const std::set<std::string>& allowed, std::string& error)`
  and is now `std::expected<std::map<std::string, std::string>, std::string> applyEdits(const std::string& reply, std::map<std::string, std::string> files, const std::set<std::string>& allowed)`:
  the refusal reason (the same text `error` held) is `result.error()`; drop the `std::string err;` argument and read `.error()` instead of `err`. The success value is unchanged. Nothing else changed: the
  name parsers (`parseState`, `parseTargetKind`, `parseDeltaForm`) and the lookups stay `std::optional` (absence is their only answer).
* **Item keys changed (C++23 adoption A0)**: `issues/<kind>/<hex>` item keys are now derived with the file's own fixed hash instead of `std::hash<std::string>`, so they are the same on every platform; a consumer that stored a key from an earlier build sees a different one.
* **Toolchain**: gcc 14 is the floor. `std::println` needs `<print>`, and MinGW gcc 16 links `stdc++exp` through `cmake/print_link.cmake` (included by the top-level and the consumer project).
* **Format (cleanup slice 5, writer side)**: Sub0Squad still calls the first-version `layeredJson` (cumulative events with `eventsFrom` 0, inline texts, `_` in revision file names); that call is gone, so Sub0Squad cannot build against the library until its PR lands. It moves to `SnapshotSpec` (per-turn events, texts by id, `%2F` names, a field-named spec) in its PR. The viewer reads only that shape: no inline texts, cumulative events, `_` file names, files without `revision`, `revisionId` and `textId`, or items without `id`. Sub0Squad's existing attempts open again only after its PR.
* **v0.5.0 breaking (cleanup slice 2, no replacement: nothing in the squad calls these; remove any use)**:
  * `Workspace::liveSessions()`.
  * `LineRange` and `ReadResult::marks` (`ReadResult::overlaid` and `labelled` say the same; the line numbers are in `labelled`).
  * `outlinersOf(paths)` (blocks.hpp).
  * `BlockIndex::textSource()` and `BlockIndex::indexedTextId(path)` (`setTextSource` stays).
  * `BlockIndex::eventLogNdjson(document)` and the snapshot bundle’s root `events.ndjson` sidecar. Read block events from the turn files in `eventsFrom` order, or from `BlockIndex::events()` in process.
  * `BlockIndex::json()`, `BlockIndex::json(eventsFrom)` and `BlockIndex::jsonFrom`: write a snapshot with `layeredJson(SnapshotSpec, index)`, which always carries `eventsFrom`.
  * `BlockIndex::writeJsonMembers`, `jsonSizeHint` and `writeEventJson` are private (`layeredJson` and the query's projection are the only callers).
  * `layeredJson(int turn, files, revisions, index, layers)` (the first-version overload: cumulative events, inline texts): write a `SnapshotSpec` (`turn`, `files`, `revisions`, `layers`) and call `layeredJson(spec, index)`; the spec writes per-turn events from `eventsFrom` and the texts once by content id.
  * `SnapshotSpec::textsById` (by id is the only form; `textsCarried` still says which texts earlier snapshots of the document carried), the `sub0canvas snapshot --texts` option, and the mock squad's `textsById` policy.
  * The hidden "issues" `layerMeta` default: a caller that wants the issues layer described sets `spec.layerMeta["issues"] = issuesLayerMeta()` (new, public); without it no `layerMeta` is written for the layer.
  * New: `revisionFileName(path, revision)`, `<path>.r<N>` with `%` as `%25` and `/` as `%2F`; Sub0Squad's `persistCanvas`, the restore in its `fork.cpp` and its portal's `revPath` replace their `/` to `_` mapping with it (the `_` names collided: `src/a_b.cpp` and `src_a/b.cpp`).
  * `splitLines(const std::string&)` in view.hpp (a private helper now; the library's own copy is `scan::splitLines`, lib/internal/scan.hpp).
  * The viewer's `src/model.js` no longer exports `resolveAnchor`, `blockText`, `jaccard` or `CARRIES`.
  * CMake options `SUB0CANVAS_BUILD_APP` (the command line builds when this is the top-level project), `SUB0CANVAS_PERF_GATE` (use Sub0Perf's `-DSUB0PERF_GIT_HOOKS=OFF`) and
    `SUB0CANVAS_BUILD_CONSUMER_TESTS` (`test_consumer_mock_squad` is always registered when `SUB0CANVAS_BUILD_TESTING` is on; label `full`).
  * The viewer's `itemKey` no longer matches an item without an `id` by kind and title.
  * `briefJson(delta, budget)` (view.hpp): `renderDelta` with `DeltaForm::brief` gives the same body.
  * `BlockIndex::setAnalysisCacheLimit` and `BlockIndexStats::analysisHits`: the opt-in analysis cache had no caller. A cache shared across clones is a later design (SCALE.md, A19).
