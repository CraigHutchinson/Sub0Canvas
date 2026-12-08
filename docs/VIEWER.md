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

The shell's provider option reads a manifest, exact snapshots, and completed changes. It exposes connection state and retries with the last
committed Fabric frontier. A document version is independent of its turn number. The reader applies event pages only after the final frontier
and every required snapshot have arrived. A gone page is retried from the same frontier. A gone frontier can be recovered from a new
snapshot manifest that supplies a consistent frontier. Opening a local folder or bundle and destroying the viewer stop the live reader.

A loopback test exercises the [shared request envelope](https://github.com/CraigHutchinson/Sub0Fabric/blob/main/docs/CONTRACTS.md#7-the-request-envelope)
with a fixture schema. The host supplies the endpoint and schema. The reader treats the serialized `frontier-1` as opaque and preserves
large Lamport values byte for byte. The wire fields are provisional until Fabric's W4 transport.
An endpoint must supply the complete set of visible document versions when it changes and return policy-filtered store cuts.
The native provider sends QueryServer event pages from a verified archive or a completed cut of a managed directory root.
Browser requests cannot override the store's hidden-tag policy. A cut that changes while paging makes the reader retry from its original
frontier. The event panel replaces its previous batch when the new cut arrives. Scoped layers reconcile with each completed cut. Source publications retain their independent identity. See the [native receiving path](QUERY.md#live-scoped-event-provider) for setup and the reader boundary.

The [scoped layer cut](QUERY.md#scoped-document-layers) identifies the authorized layers independently of the immutable source publication.
The native viewer fixture changes an item without publishing new source, then revokes it while pinned. Archive and offline replay use the same scoped
projection.

[Shareable context links](QUERY.md#shareable-viewer-context-links) name the document and verify the requested turn, block and item before
displaying the view. A verified archive pin also identifies its event frontier.

## Growing text and saved transcripts

A provider of growing text adds complete visible feed declarations to the manifest and completed changes. Each `text@1` feed has a stable key
and a label. The reader asks for the next UTF-8 byte offset of each channel independently and appends only complete replies for the requested key.
A provider that has shed earlier bytes supplies an explicit cut and the offset of the first retained byte. The panel marks the omitted range,
keeps the reader's held scroll, and offers the durable item when its matching document, layer, and key arrive. A completed stream can stop polling
before that item arrives. Revoking a declaration or refusing access discards that live text. An offline interval keeps the reader's last
confirmed offsets and reports that the feed is unavailable. The local native provider reads
[append-only text channels](QUERY.md#live-text-channels) and applies the store's hidden-tag rules. The [saved transcript handoff](QUERY.md#saved-transcripts) resolves an authorized control
item to its captured text in both live and archived stores. Offline export includes visible saved transcripts from the same archive. Nothing writes captured text into this binding yet.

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
