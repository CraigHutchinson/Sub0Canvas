# The viewer shell

Status: as built. What the Canvas Web viewer (`index.html`, `src/`) does for a host and from a provider. The protocols are in [QUERY.md](QUERY.md), the
extension data it composes pages from in [views and extensions](clean/views-and-extensions/README.md), its interaction budgets in [AUTHORING.md](AUTHORING.md) section 3.2, and what is
left to build in the [front-door brief](sessions/canvas-front-door.md). It has no dependencies and no build step, and names no consumer.

## What it opens

* A folder, document files or an offline replay of `layered-doc-1` snapshots.
* A repository read on demand (`?repo=`): a commit, or the working tree (`&rev=worktree`) with typed edits and who else is in it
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

The bar at the top of the code pane swaps how the same files are presented (a presentation option, kept while the reader changes file or turn, and not a
route): **Canvas** is the blocks, folds and layers; **Raw** is the folded view an agent or consumer gets from the CLI and SDK, the one function and not a copy of
it. **This file** is `sub0canvas fold FILE LEVEL` for the open file: the folding source's rendered text at the chosen level (`full` when none is chosen) with the
reader's own folds, so the folding bar stays and drives it. **Whole project** is one workspace fold, the request `sub0canvas fold --file ... --workspace-budget`
makes: every file of the turn that has been read, each under its path in path order, at the chosen level with the reader's folds, within one combined **Budget**
(none, 16, 64 or 256 KiB) that the planner shares out across the files. One request holds at most 64 files and 700 KiB of text (the tool's limits), and a file left
out says so. A project that is read lazily says how many files are not read and how many folders are not listed, and **Read more** takes a bounded step (25
folders, 50 files) so a large repository is never read at once. **Copy** puts the shown text on the clipboard, a file with no text (binary, unread) left out. A
document with no folding source (a static bundle) shows its file text.
The raw view is in the route (`raw=file|project`, with `level` and, for the project, `budget`), so a shared link reopens it; values the viewer does not offer are no setting.
**Whole project is a presentation toggle over the files read so far, not a project fold.** It has one global level, at most 64 files and 700 KiB per request, and no
folder rows, runs, summaries or per-region level choice; the source's fold call takes only a list of documents with their texts. What the viewer lacks is the
**root** ([FOLDING.md](FOLDING.md) 11.2a): the project, a folder or a file as the anchor of a folded canvas, listed from the source and not from files already
read. The viewer's Canvas-mode root is the slice after the library's ([BACKLOG.md](BACKLOG.md)); it replaces `foldedProject` and these caps.
Tested by `test/view-shell.test.js` ("the raw canvas view", "the raw view is in the route"). Not yet: a static bundle's raw view as the agent's ([BACKLOG.md](BACKLOG.md#the-viewer-and-its-server-what-is-left)).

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
