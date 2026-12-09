# The viewer shell

Status: as built. What the Canvas Web viewer (`index.html`, `src/`) does for a host and from a provider. The protocols are in [QUERY.md](QUERY.md), the
extension data it composes pages from in [views and extensions](clean/views-and-extensions/README.md), its interaction budgets in [AUTHORING.md](AUTHORING.md) section 3.2, and what is
left to build in the [front-door brief](sessions/canvas-front-door.md). It has no dependencies and no build step, and names no consumer.

## What it opens

* A folder, document files or an offline replay of `layered-doc-1` snapshots.
* A repository read on demand (`?repo=`): a commit, or the working tree (`&rev=worktree`) with typed edits and who else is in it. The header's repository picker
  lists the names the local server has registered (names only) and is hidden when no server answers
  ([the server](QUERY.md#the-server-and-its-sessions)).
* An event provider: a live scope or an archive, followed, pinned and replayed (below).

## Hosting

The static shell accepts `S0CanvasViewer.mount(host, options)`. The host supplies the `data-canvas-part` slots shown in
`index.html`. Each instance owns its pane state and accepts folder or bundle entries through `load(entries)`. The optional route reads and
replaces the hash and subscribes to changes. The standalone page supplies the URL adapter, while embedded hosts can omit it. Call `destroy()`
to remove the instance's handlers and release its panes. The shell tests mount independent hosts and switch turns in the demo while checking retained
code rows, inspector history, folder folds, scroll, and the focused search input. Lists are not windowed yet.

## The provider

What a source supplies, what the page checks and what a refusal does are in the [provider seam](clean/provider-seam/README.md).

The [shared request envelope](https://github.com/CraigHutchinson/Sub0Fabric/blob/main/docs/CONTRACTS.md#7-the-request-envelope) is exercised by a loopback test
with a fixture schema; the wire fields are provisional until Fabric's W4 transport. An endpoint returns policy-filtered store cuts. The native provider sends
QueryServer event pages from a verified archive or a completed cut of a managed directory root, and browser requests cannot override the store's hidden-tag
policy. The event panel replaces its previous batch when a new cut arrives. See the [native receiving path](QUERY.md#live-scoped-event-provider) for setup.

The [scoped layer cut](QUERY.md#scoped-document-layers) identifies the authorized layers independently of the immutable source publication.
The native viewer fixture changes an item without publishing new source, then revokes it while pinned. Archive and offline replay use the same scoped
projection.

[Shareable context links](QUERY.md#shareable-viewer-context-links) name the document and verify the requested turn, block and item before
displaying the view. A verified archive pin also identifies its event frontier.

## Growing text and saved transcripts

How feeds are declared, read and refused is in the provider seam's [spec](clean/provider-seam/spec.md#3-feeds-and-transcripts). The panel marks an omitted
range, keeps the reader's held scroll, and offers the durable item when its matching document, layer and key arrive. The local native provider reads
[append-only text channels](QUERY.md#live-text-channels) and applies the store's hidden-tag rules. The [saved transcript handoff](QUERY.md#saved-transcripts)
resolves an authorized control item to its captured text in both live and archived stores. Offline export includes visible saved transcripts from the same
archive. Nothing writes captured text into this binding yet.

## Canvas or raw

**Proof of concept** (the root view): the bar at the top of the code pane swaps how the same files are presented, and sets the root of the view. Both are presentation
options, kept while the reader changes file or turn; the root and what shapes it are in the route.

**Canvas** is the blocks, folds and layers; **Raw** is the text an agent or consumer gets from the CLI and SDK for the same request, the one function and not a copy
of it. **This file** is `sub0canvas fold FILE LEVEL` for the open file: the folding bar drives it, and Raw prints its rendered text.

**Folder** and **Whole project** are the root ([FOLDING.md](FOLDING.md) 11.2a): one folded canvas anchored there, the library's root fold (`sub0canvas fold --request`
with a `root`, through the source's `fold` call and `/rpc`). Canvas draws its answer as folder rows (`dir/  14 files`, opened or closed), file rows (a header and the
file's own numbered lines, or its name alone), runs of untouched files, and each shown file's declaration rows, one view and not a pane per file. **Everything at**
sets one level for all under the root (Auto leaves the library's default: closed folders and runs, nothing read); the reader's own levels stay and beat it. Each folder or file row has its own level
(Auto, Line, Names, Context, Decls, Full), a folder's for all inside it, so two core modules can sit at declarations while the rest is at names. Clicking a row
opens it (a folder one level, a file to its full text, a declaration row its lines) and clicking it again folds it back, with what was opened inside it. **Root** on a
row anchors the view there, and **Up** moves it to the folder above. **Budget** (none, 16, 64 or 256 KiB) is one combined allowance the planner shares out.
**Raw** prints the answer's rendered text, the same request; **Copy** puts it on the clipboard.

A repository need not be read to be shown. The page lists folders (a listing, no file bodies) and sends the listed files as the request's documents, a read file with
its text and the rest by name alone; a file shown above its name line that has no text comes back as unavailable, and the page reads it and asks again, so only
files the view opens are ever read. Listing and reading go on a step at a time (64 folders, 48 files); a bar says how many files are not read and folders not
listed, and **Read more** takes the next step. One request holds 4096 files and 600 KiB of text (counted as the bytes sent); the pane says how many listed files are
left out past the first, and which shown file was left unread past the second. A request that fails shows its message, not the previous answer. A document with no folding source (a static bundle) has no root and shows its file text.

The route carries `raw=1`, `root=folder|project`, `at=DIR`, `base=LEVEL`, `budget` and `sets` (the reader's levels as JSON, at most 64), and values the viewer does
not offer are no setting.

Each derived row of the answer carries a `role` (folder, openFile, file, run, moreFolders, absent, unavailable), which is what the page draws from; the text is for
reading only.

Tested by `test/view-shell.test.js` ("the raw canvas view", "the root view is in the route"), `test/fold-lab.test.js` ("a document with no text", "the root view model",
and the model over the real tool's answer).
Not yet, as a proof of concept: see [BACKLOG.md](BACKLOG.md) for the known gaps; a static bundle's raw view as the agent's ([BACKLOG.md](BACKLOG.md#the-viewer-and-its-server-what-is-left)).

## Follow, hold and pin

The viewer reads the native activity projection and uses its opaque touch identities. Clicking a lane selects its exact writer
and section. An activity receipt names an exact provider document version and can follow a retained revision past the tip. Latest uses the empty selector and a configurable dwell. Navigating or scrolling holds the selection. Resume applies the newest
matching focus when its recorded target is available. Focus links carry `follow` as an encoded selector and optionally `held=1`. Held links and pins carry the exact source receipt when one was recorded.

A session pin freezes the displayed document snapshot, event batch and streams. Check changes reports visible events received while pinned.
Unpin returns to the tip. Where the provider has a source scope the pin is a [link](QUERY.md#pins) that reopens the cut, live or archived; otherwise it stays
in this browser instance. The [offline replay export](QUERY.md#offline-archive-replay) provides per-lane touch, turn and play controls
from an opened folder.

## The two-lane fixture

The [two-lane scenario](../fixtures/front-door/scenario.json) is driven by
[`test/view-shell.test.js`](../test/view-shell.test.js) through the native provider. It starts with a waiting stream, publishes exact same-turn
source versions while the viewer is open, delivers a late event from another lane, and exercises follow, hold, resume, pin and return to the tip.
It opens the saved transcript, reopens an archive pin, and replays that same archive through the plain offline shell without the fixture extension.
The fixture checks that the private item stays out of delivery and replay.
