# Canvas end-to-end review, 2026-12-23: findings ledger

Every finding, its severity, what happened to it and the case weighed both ways before acting (owner: the existing behaviour may be wrong, or right and the
finding wrong). Commits are on the branch this file arrived with; planned items live in [BACKLOG.md](../BACKLOG.md#next-phase). Delete this file once the
branch is merged and its open rows are in the backlog only.

Severity: **high** = wrong or lost data, or a view an agent cannot trust; **medium** = misleading, a crash on unusual input, or cost that grows badly;
**low** = tidiness.

## Fixed

| # | sev. | finding (verified in code; a test fails without the fix unless said) | for | against | taken |
|---|---|---|---|---|---|
| 1 | medium | A budget floor re-rendered, re-read and re-parsed the whole view for every file and level: about F squared renders for F files | the cost grows with project size, and each probe over git starts reads | a second costing path can drift from the renderer | each file measured once per level, texts read once; the final view is still rendered whole. Checked against a full render on every probe (temporary assert) |
| 2 | high | A line over 1,000 bytes was cut part-way in a view | the owner's rule for this review: omit whole units, never cut | **reverses FOLDING 14.4 choice 7** ("clipped at 1,000"): a cut line showed its start, which names a long declaration | left out as a one-line fold naming its size and the READ that returns it whole. Owner may prefer the old choice |
| 3 | high | A SEARCH edit wrote LF lines into a CRLF file | mixed line ends in the user's file; line edits already kept CRLF | a model that meant LF is overridden, but a reply cannot express that anyway | the replaced lines' ending is kept |
| 4 | high | A line or symbol edit dropped the code fences written into a Markdown file | silent loss of content | models do wrap replies in fences | code files unchanged; in Markdown only a pair naming `markdown`/`md` is taken as wrapping |
| 5 | high | A line edit at the top of a file with a byte order mark lost it, or left it mid-file on an insert before line 1; views printed it | encoding marker corrupted by an unrelated edit | a line operation can no longer remove the mark (a whole-file replacement can); an event log recorded earlier in which a line edit removed it no longer replays | kept first, not printed. The log case needs someone to have deleted the invisible mark in a line edit; new records are checked by trial before they are written |
| 6 | medium | Delta `brief` cut names at a byte: invalid UTF-8 possible, two keys could collide | broken JSON | `brief` is size bounded; whole names could grow it | long kind and actor names are counted, not listed; overlap paths whole (their number is bounded) |
| 7 | medium | Fold labels cut names and include paths mid-word (48 and 240 bytes) | a cut name cannot be asked for | longer rows | names whole, items listed whole and the rest counted. Prose excerpts (docstring, first line) stay excerpts: rejected, they are quotations, not addresses |
| 8 | low | Error messages quoted text cut mid-character | invalid UTF-8 in messages sent on as JSON | none | quoted on a character boundary, marked |
| 9 | medium | An isolated MCP view stopped mid-section at its budget | partial code invites a wrong edit | at a tiny budget nothing is shown where one row was | a section is whole or folded |
| 10 | medium | MCP lock names passed the 255-byte file name limit for deep paths, so those files could not be edited | real trees reach it | a digest name is unreadable | digest only past 200 bytes |
| 11 | medium | `renewClaim` dereferenced null when the given policy lacked the claim's mode | crash from a caller's data | callers normally pass one policy | returns an error |
| 12 | medium | `FileSystemSource::list` listed a nested `.git`, so a folder of clones folded their object stores | noise and cost, binary files | someone might want to browse `.git`; no view operation needs it | skipped |
| 13 | medium | The budget line of a project fold printed after the first file (recorded in the sandbox list) | it speaks of the whole view | expected text changes | last row |
| 14 | medium | A project view of names alone could pass its maximum in silence, though FOLDING 4.5 says it says so | verified: no file text, so no reduction and no notice | none | said |
| 15 | medium | No library source over a live canvas (a test double only), which a consumer's view of its own work needs | the end state reads the canvas | more public surface | `CanvasSource`, tip or pinned; the test double renamed `SteppedCanvasSource` |
| 16 | medium | FEATURES and FOLDING mixed built and planned, with stale claims (viewer "read-only", query "no transport", presence "planned", header rows "not charged") | each checked in code | | split into current, planned and end state |
| 17 | low | BACKLOG held done items and several lists of open work | | condensing can lose detail | one next-phase list; numbered items kept |

## Planned

| # | sev. | finding | why not now | where |
|---|---|---|---|---|
| 18 | high | The MCP server splices files, resolves symbols and keeps claims in Python beside the C++ canvas, against DECISIONS section 13; its claims and the library's do not see each other | a rewrite of the server's write path needs command surface first | N4 |
| 19 | medium | The maximum is not hard: overlay rows and per-file-batch notices are outside it; no consumer cost function | needs one search over files, folders and overlays | N1 |
| 20 | medium | Distance from focus is the caller's to compute; `floor` and `nearest` are not on the CLI or MCP | design of the focus input | N2, N7 |
| 21 | medium | Fold levels are not kept in a view record | format change | N3 |
| 22 | low | Three string views (`foldedViewFor`, `sectionViewFor`, `regionView`) duplicate the planner; `foldedViewFor` estimates 60 bytes a fold | the consumer calls two of them: removing now breaks it | N5 |
| 23 | low | Sandbox answers known wrong (wrapped import tail, scope-closing lines, `= default` destructor) | outliner work | N8 |

## Rejected, with the reason

| finding | reason |
|---|---|
| `Canvas::addFile` over an existing path inside a `CanvasTrial` is not rewound | it is documented to reset the path's history; no caller does it inside a trial, and a guard would cost every mark |
| `answerRead` stops at 160 lines | whole lines, and the header states the range shown, so the reader can ask on |
| `canvas_grep` stops at `maxMatches`; a project view reads at most 512 files; a folder lists 64 closed subfolders | whole units, each says what it left |
| `canvas_zoom` folds twice to tell whether a target matched | bounded by one file's fold; the alternative is parsing rendered text |
| The Web editor's check-then-rename can still lose a write made between them | the smallest window a portable rename leaves; a journal records the intent |
| Predictable `serve` session ids | reachable only over its own stdio or behind the bridge's per-run token |
| Local HTTP surface (host, origin, token, static files, argument passing) | reviewed, nothing to change |
| `renewClaim`-like null uses in the claim reducers | the reducers use the one registered policy, which validated the mode at take |

## Second pass, no finding

View-definition evaluation (depth, node and interval bounds, path checks), the browse queries, the live-text index, hunk parsing, the git-ref log's
compare-and-swap append and the view catalog's host: inputs are bounded and refused whole.

## Not reviewed in round 1

Read lightly or not at all: the outline providers and Tree-sitter engine; block index, hunks and body store; store reducers, inbox, link policy and audit;
resolver and anchors; view catalog planning; the core `query-1` layer; revision index, block tables and the native protocol; event provider, scope
archive and browse session; the Web viewer's scripts (checked only for markup injection); the desktop, Python and VS Code viewers; benchmarks, tools and CMake
beyond the module list. No timing run, sanitizer build, Windows build or browser check was made. Round 2 took these up (below).

## Round 2

The parts round 1 did not review closely, N1, N4 and a second pass over round 1's own changes. "Major" is **high** above.

| # | sev. | finding (verified; a test fails without the fix) | for | against | taken |
|---|---|---|---|---|---|
| 33 | high | A source anchor cut its quote and context at a byte: any character of more than one byte near the quote gave JSON no reader takes | comments in real code hold such characters | the context can be a few bytes shorter | cut between characters; a quote grows to the whole character |
| 34 | high | The store emitted text that is not UTF-8: the fold skipped the event while the call said it was applied, `putLayer` then dereferenced the missing item, and a file log of the line could not be opened again | producers pass compiler and model output | a caller that ignores `rejected` now loses the item quietly | refused whole (`rejected`, or an error); the log codec refuses the line too |
| 35 | medium | An inbox delivered link and tag events naming a private item or tag (R-BB-10) | the query layer already hid them | a subscriber no longer hears of a link to a private item | one rule (`hiddenByTags`, `visibleStoreEvent`) for the snapshot, query and inbox |
| 36 | medium | A checkpoint left out subscriptions, claims and views, and restoring it lost them without a word | documented, but nothing enforced it | such a checkpoint is now useless until reducers write their state (backlog 13, item 10) | marked partial; `restore` refuses it |
| 37 | medium | `Store::emit` of an ephemeral kind returned another event, or read an empty list | public call | none | the event is returned and not held |
| 38 | low | An inbox reader kept across a restore indexed the old history | | | rebuilt on a new restore generation |
| 39 | low | An unknown member name was echoed cut inside a character | | | cut between characters |
| 40 | medium | The maximum was not held with overlays: their rows were not charged (the rest of #19) | a maximum must be one | about 16 trial copies of the views when overlays and a maximum are both given | content folds first, then record rows down to counts; a view nothing brings under says so |
| 41 | medium | A floor's one-file probes counted every other file's records as unplaced, so files stayed folded (from round 1's #1) | | | a floor counts content only |
| 42 | low | `#!/usr/bin/env -S python3` named no language | | | options and settings skipped |

Planned: #18 (N4) stays **high** and open. There is no claim command and no claim store for a directory without git, so it is three seams of work, set out
in a brief (done since: `sub0canvas edit` and `claim`). N1's consumer cost function stays planned: a feature, not a way past the maximum.

Weighed and left: a file removed from a block index still counts in its outliner list; `blockHistory` materialises the log once per merge depth; an edit
cancelled in the Web viewer while the server is preparing it leaves a confirmation nobody answers; the VS Code folder fold takes the first workspace folder;
a commit subject that is not UTF-8 goes into a history snapshot as it is.

Round 2 read closely: outline providers and engine, block index, hunks, body store, store, inbox, link policy and audit, activity, visibility, event and
frontier, file log, anchors, resolver, query, view catalog, revision index, block tables and native frames, event provider and pins, scope archive,
directory and removal, browse and workspace sessions, the Python, desktop and VS Code viewers, the server's Node bridge and guard, module checks.
Sampled only: `src/view.js` (patching, repository, presence, edit and provider paths). Not read: `bench/`, the Sub0Perf half of `CMakeLists.txt`, the mirror,
gold and k0 tools, `src/graph.js`, `markdown.js` and `extensions.js`. No timing run of the benchmarks, sanitizer build, Windows build or browser check.

## Round 3

The code the backlog work added since round 2 (the C++ writer and claim book, virtual blocks, kept folds, focus ranking and cost, `foldText`, several-file
publication), then the parts no round had read. "Major" is **high** above. 2 major findings; both are fixed.

| # | sev. | finding (verified; a test fails without the fix unless said) | for | against | taken |
|---|---|---|---|---|---|
| 43 | high | A publication journal found in the directory was carried out for any path it named: a repository holding `.sub0canvas-lock/publish.json` wrote files outside itself, or a git hook, at the next edit | a repository's files are not trusted input | someone who can put files there could edit many of them anyway, but not outside it, nor in `.git` | recovery and publication write only under the directory, never in git's folder or the book's; a tree is not written through a link |
| 44 | high | A file was created through a temporary file of one fixed name. After a process ended between linking and removing it, that name was a second name of a real file, and the next creation overwrote it | lost data | the window is small | a temporary name nothing holds, for creation as for replacement; synced before it takes the name |
| 45 | medium | A several-file publication that failed part way left the earlier files written, against "all or nothing" | the caller retries the whole and meets its own half | putting back can itself fail | what was written is put back; the message says so when it cannot |
| 46 | medium | A claim on a section of a file too large to outline, or in Python with lone carriage returns, held nothing | another actor's claimed lines were overwritten | such a claim now holds the whole file for up to its time | where no section can be told, the claim holds the file |
| 47 | medium | The claim book followed a link out of the directory; a log torn in its first line refused every writer until removed by hand | | | a link is refused; the torn log, which holds nothing, is removed |
| 48 | low | The claim book was listed as project content and could be committed, the journal's source text with it (as the Python server's was) | | a team might want claims in git; they expire in a minute | the book ignores itself and the directory source skips it |
| 49 | low | A malformed `puts` entry was reported as a failure after the files were written; a claim writer name with a bad `%` escape ended the process (no test) | | | read before anything is written; decoded without throwing |
| 50 | medium | A batch that had searched past a file that is not UTF-8 could not publish: every file read was decoded again (a regression against the Python writer) | | | a file only read is compared as bytes |
| 51 | medium | A Python import wrapped other than after its opening bracket, or over a backslash, ended its import run early, so an isolated view hid part of the statement | | | brackets are counted |
| 52 | medium | A scratch block ignored claims: any writer replaced or discarded another's claimed block | FOLDING 16: a block is claimed as a file is | a signature change (`now`); no consumer calls it yet | refused under another writer's write claim |
| 53 | medium | A region or scratch record that was not UTF-8 reported success, was skipped by the fold, and stopped a file log | as round 2's #34 | | refused |
| 54 | low | An unpinned view kept a fold of a folder it does not have; `dropFold` asked for no capability (no test for the second) | | | refused |
| 55 | low | K0 left the headless browser running when it never answered | | | stopped, and its profile removed |

Also done from the backlog: the project view prints each scratch block's card (R-FOLD-33) and names a submodule it leaves out; the snapshot and outline tests
read the sandbox.

Weighed and left: `src/view.js` was read in full and not split (its panes share one state and render closure, so a split passes that state around and finds no
fault; the owner sets no line limit); the Web editor lets a person save Python that does not parse (the refusal is the agents' writer's), and takes the claim
book only to look, so a claim taken between its check and its write is not seen; two names for one section can each be claimed, and the second writer is refused
at the write; a removed or closed-folder record is still charged to a project view's listing.

Read in part only: `bench/` (the rows changed since round 2 and `bench_session.cpp`), `tools/k0` (`run`, `env`, `cdp`, `judge`), `tools/mirror` (`cli`,
`outputs`, not the generator). No timing run, sanitizer build, Windows build or browser check.

## Round 4

Hostile repository content against the writer, the claim book, `serve`, the MCP server and the editor extension, then what was still unread. "Major" is **high**
above. 4 major findings; all are fixed. Two are Windows behaviour fixed and tested from Linux, **not run on Windows**.

| # | sev. | finding (a test fails without the fix) | for | against | taken |
|---|---|---|---|---|---|
| 56 | high | Looking at a folder of a cloned repository could run a command that folder held (verified by running it) | a repository's files are not trusted input; agents fold folders by name | plain git does the same by default, and it takes naming that folder | git is told to use a bare repository only when named; one that no surrounding repository tracks is still named |
| 57 | high | The MCP server's search and listing followed a file link out of the workspace and returned what it found (verified) | an agent is told it reads the workspace | a person may link outside files in on purpose: a named path already refused them | a link is read only where the file it names could be asked for; the noted last-write path is held to the same |
| 58 | high | The editor extension and the MCP server could take the executable from the workspace folder (Windows searches it first) | running what a repository holds | needs no executable configured; Windows only, from documented search order | only absolute `PATH` entries; the extension never starts a bare name |
| 59 | high | The writer's refusal of git's folder and the claim book missed the other names Windows gives them, so a journal or an edit could reach a hook | as #43 | Windows only, from documented name handling | refused under those names on every system |

Read this round: `tools/mirror/mirror.js` (a pure generator), the benchmark rows of git, claims, store, inbox, outliner, resolver, history, query and roofline,
and the k0 browser client: no finding.

Weighed and left: a publication journal that came with a repository is still carried out inside it (its author already controls that content); a claim book that
came with a repository can hold a section until its stated time, and its actor names are printed to the agent; K0 and the benchmarks are developer tools run on
inputs their user names.

Still not read line by line: most of `bench/bench_canvas.cpp`, `bench/corpus.cpp` and the rest of `tools/k0` (searched only for what they delete, start or
write). No sanitizer build, Windows build, browser check or timing run.

## Round 5

One surface: every way content of a repository or workspace (files, names, links, git configuration, the claim book and review records, event payloads) could run
code, or read, write or disclose outside the workspace. The surface was listed first, then attacked. "Major" is **high**. 2 major findings; both are fixed, none
remains open.

### Inventory and guard

| surface | where | guard |
|---|---|---|
| process: git | `git_reader` `gitProcess` (all git runs), the kept `cat-file` | one builder: argv, no shell; repository variables dropped; no fetch or prompt; `safe.bareRepository=explicit`, a bare repository named only by `ownBareRepository` (**#60**) |
| process: Python syntax check | `worktree_write` `pythonRefusal` | `-I`, text on standard input, only parsed |
| process: the CLI | MCP server, VS Code extension, Copilot tool, `serve.mjs`, line workers | argv; executable from a setting, the checkout or absolute `PATH` entries; on Windows Sub0Platform looks up bare names on `PATH` alone |
| git arguments | revisions, pathspecs, ref names, object ids | `revisionName`, `--`, `--literal-pathspecs`, `encodeRefName`, hex checks |
| path join: working tree reads | `FileSystemSource` (fold, worktree tip, editor, snapshot **#64**) | `pathOf`: relative, no `..`, no link on the way |
| path join: agent writes | `edit`, journal recovery, `materialise` | `fileIn`, `writableUnder` (inside the root, never git's folder or the book's) |
| path join: MCP server | files, dirs, grep, listing, batch shadow folder, noted cursor | resolve then within the root (and the lock); listed links held to the same |
| path join: program state in a directory | claim book, scope metadata, body store | `linkIn` (**#61**); committed book unused (**#63**); ids checked |
| path join: stores and archives | scope segments, archive manifest, live text channels, review and edit journals | regular files only, names checked against the listing; journals are in git's folder |
| local server | `serve.mjs` routes, static files, `/rpc`, `/outline`; `sub0canvas serve` handlers | loopback, own host and origin, token; repositories by name; static allow-list; edit paths must be listed files |
| rendering | Web viewer, MCP app viewer, VS Code, Qt and PySide viewers | DOM text nodes and `textContent`; links only `http`, `https`, `mailto`; images named, not fetched; plain-text documents; tooltips escaped (**#62**) |
| hooks and tools | pre-push, Copilot extension, `tools/` | developer code of this checkout, run on inputs its user names |

### Findings

| # | sev. | finding (a test fails without the fix) | for | against | taken |
|---|---|---|---|---|---|
| 60 | high | A cloned repository with the files of a bare layout committed at its root ran the command its committed `config` named, on a fold of it (verified) | cloning and looking is the ordinary use | none | a folder holding `.git` is never taken as bare |
| 61 | high | A scope root or body store holding a link had sealing, locks or bodies written through it, over any file the person can write | as #43 | needs `scope` run on a directory someone else filled | any link in the metadata, or a linked body folder, is refused |
| 62 | medium | A heading, signature or name shaped like markup was drawn as markup in a desktop tooltip, loading what it named (on Windows, a network share) | hovering is enough | a tooltip no longer renders intended emphasis, which no source has | escaped, in both desktop viewers |
| 63 | medium | A committed claim book: its journal rewrote files at the first edit, and its claims held sections and put its own actor names in front of the agent | round 4 weighed it as the author's content; but the rewrite happens later, out of review | a team cannot share claims through git, which they could not rely on anyway | a book git tracks is unused; writers refuse and say why |
| 64 | low | The worktree snapshot read `.sub0canvas/config.json` through a linked folder | | | read as every working file is |

Re-weighed from round 4: the committed journal and claim book are reversed (#63); K0 and the benchmarks as developer tools stands.

Weighed and left: a repository's **own** `.git/config` (monitor, filter and signature commands) is obeyed as git itself obeys it, which a clone does not carry but a
directory copied with its `.git` does; a bare layout with no checkout around it, named by the person (`--repo`, `--rev`), is their repository; a path inside `.git`
can be read when asked for by name, a link to it included, since it is inside the workspace; VS Code resolves the MCP provider's `python` itself; the folding lab's
Python mode imports from the server's own directory.

The C++ desktop test was run in a build with Qt, and the PySide test against a local PySide6; neither is in the default build. Not run: Windows, a browser,
sanitizers, timing.

## Round 6

Challenge the round-5 inventory and re-attack its guards; then the core where a fault loses or corrupts data silently. "Major" is **high**. 1 major finding;
it is fixed, none remains open.

| # | sev. | finding (a test fails without the fix) | for | against | taken |
|---|---|---|---|---|---|
| 65 | high | A reply to a comment made with `--local` went to the shared store unless it too said `--local`: its title repeats the private comment's first line, and it carries the anchor (verified). The reply's own key was not yet private, and its put precedes the link that names the parent | `refs/sub0canvas/` is what is pushed, and a push cannot be taken back; the documented rule is that a reply to a private comment is not published | none | what a batch links to a private item is private with all its events; an appender that does not read back its own events remembers them too. A reply already in a shared store stays there |
| 66 | low | A claim taken, released or checked through `edit` was named as the request spelled it (`./m.py`), so it held nothing against a writer of `m.py` | `claim take` already names a file as its file is | only a direct caller of `edit` spells paths so | one name, as `claim` gives it |

Inventory challenged, nothing found to change: git invocations (one builder; no subcommand that runs a textconv or a hook of repository content), the
bare-repository and committed-book rules, `linkIn`, Qt labels beyond the tooltips (those that take repository text are plain), the extension's executable
setting (restricted in an untrusted workspace), committed `.sub0canvas/config.json` (it only names the document and policies).

Weighed and left, new: a bare layout that is untracked content of a checkout (an unpacked package) is run when a fold names it, as plain git does: it is not
the repository's content, and a tighter rule would refuse a catalog kept inside a project; on a filesystem that ignores case (macOS), naming a committed bare
layout in another case than git tracks it may pass `ownBareRepository` (not run); where git cannot answer (no git on PATH, a repository it distrusts) a claim
book is used as if uncommitted, since refusing would stop edits for people whose git is bundled in another program; `Session::land` drops a pending change that
is only a final newline or line endings. The round-5 left items stand.

Read this round: the store and its checkpoint, canvas transactions and recorded edits, reply edits, the two event logs and the two-store document, the
document editor, publication and recovery, view and session records, landing and advance, kept folds. No timing run, sanitizer build, Windows or macOS build,
or browser check.

## Round 7

The class round 6 found (private or local data reaching a shared, published or pushed place), then what round 6 did not re-read. "Major" is **high**. No major
finding; none remains open.

| # | sev. | finding (a test fails without the fix) | for | against | taken |
|---|---|---|---|---|---|
| 67 | medium | `Session::stage` and `land` dropped a pending change of only the final newline, and `land` reported one of only line endings as applied while writing the old bytes (the item round 6 left) | success is reported and the read text is lost | a model that writes LF over a CRLF file may not mean it; a direct reply already writes it | written as a whole file when the file is as it was at the pin; else refused and kept. A change of content still takes the file's endings. A pending read now also marks deletions |
| 68 | medium | A view's record left out `scope.writers`: a fork, and `view()`, lost the filter | silent widening | no consumer sets it | written and read, only when set |
| 69 | low | Notes on a block were dropped when it was retired, and those written while it was retired were filed nowhere; a revived id had none | undo and cut-and-paste retire and revive | only the library's callers note blocks | kept under the block's own id |

Weighed and left, new: after `--local` sets the state of a shared item, later writes about that item (a state, a reply) stay private without saying so. It is the
documented rule ("anything about an item the private store holds"), and a `--local` edit of a shared comment makes its title private, which a reply repeats;
publishing more needs the owner to say which private writes make an item private. Ending a claim reopens a `held` item even when a person held it before the
claim, as `claims.hpp` states. A commit subject that is not UTF-8 (round 2) and the other earlier left items stand.

Read for the first class, nothing found: the review host and two-store append, the view catalog's publish and restricted heads, scope replay and archive export,
the event provider and pins, live text and transcripts, link and layer projection. For the second: claim reducers, store merge, replay and checkpoint, the
revision index, resolver and anchors, scope archive, seal and removal, the file log and body store, view records; in the block index, update, revive, retire and
merge (not the outliner policy code). No timing run, sanitizer build, Windows or macOS build, or browser check.
