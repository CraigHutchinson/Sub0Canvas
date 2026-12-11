# The query protocol: `query-1`

Status: **built**. First slice 2026-11-24 (V1a-q): `lib/include/sub0canvas/query.hpp`, `lib/src/query.cpp`, `lib/tests/test_query.cpp`, `bench/bench_query.cpp`. Later sections add the live scoped event provider, saved transcripts and offline archive replay (section 2) and the git-backed source with the server and its sessions (section 10). This is the one
home of the request and response schema. Design: [AUTHORING.md](AUTHORING.md) section 3.1 (live views), decision D7 (protocol first, independent of transport) and D11
(one projection definition) of [DECISIONS.md](DECISIONS.md) section 5; requirements R-AUTH-1, R-AUTH-13, R-AUTH-14,
R-AUTH-16, R-AUTH-17 ([REQUIREMENTS.md](REQUIREMENTS.md)).

The query layer is **pure**: a JSON request in, a JSON response out, over a `QueryDocument` (files at revisions, borrowing a `BlockIndex` and a `Store`). No transport and
no I/O: the stdio and HTTP transports (D7) and the page's windowing (V1a-page) call `QueryServer::handle(request) -> response`.

## 1. Envelope

The envelope is the shared one (Sub0Fabric [CONTRACTS.md](https://github.com/CraigHutchinson/Sub0Fabric/blob/main/docs/CONTRACTS.md) section 7), implemented once
by the `envelope` module, which [`review-1`](AGENT_REVIEW.md) uses too. What follows is how `query-1` fills it.

Request: one JSON object. `op` is required; `schema` (if present) must be `"query-1"`; `id` (a string or a whole number) is echoed.

Success: `{"schema":"query-1","ok":true,"op":"tree","id":..,"at":{..}, ...payload..., "unknownFields":[..]}`.

Error: `{"schema":"query-1","ok":false,"op":"tree","id":..,"error":{"code":"..","field":"..","message":".."}}` (`op` and `id` only when the request got that far).
Codes: `bad-request`, `unsupported-schema`, `unknown-op`, `unknown-field` (policy `reject`), `not-found`, `not-a-folder`, `bad-cursor`, `not-available` (the document has no
index or store), `gone` (events no longer held), `too-large` (request over `maxRequestBytes`). Never an exception or an empty reply.

`at` is the position the answer was computed at: `generation` (document revisions recorded), `indexEvents` (block-identity events, when an index is attached),
`storeHead` (lamport of the last store event) and `storeEvents` (events folded). A client compares `at` between answers to know what it holds is current; the event stream
(`events`, and later SSE) says what changed.

## 2. Operations

Every list takes `limit` (default and maximum per operation are policy, section 5; a larger limit is clamped and the response says `"clamped":true`) and `cursor` (opaque:
use the `next` of the previous page; `next` is `null` on the last page). Every list response carries `entries` and `next`.

| op | request | answer |
|---|---|---|
| `info` | | `ops`, `policy`, `files`, `index`/`store` present, `layerCount`, `storeFrontier` when attached |
| `tree` | `path` (folder, `""` the root) | `path`, `folders`, `files` (direct), `filesBelow`; `entries`: folders first then files, by name. Folder `{name,kind:"folder",folders,files,filesBelow}`; file `{name,kind:"file",revision,revisionId,textId,bytes,lines[,support]}`, `support` (`legacy` or `none`) only when an index says no tree-sitter grammar reads it. No text, no block. Cursor `d:<name>` or `f:<name>` (the last name sent: a page costs its entries, not its offset) |
| `coverage` | `path` (folder) | `path`, `filesBelow`, `scanned` (files this page examined, at most `maxScan`); `coverage`: the rows of LAYERED_DOCUMENT.md `index.coverage` for those files. A scope larger than a page is summed over pages; the cursor is the last path examined. Needs an index |
| `file` | `path` [+ `revision`], or `textId`; `offset`, `maxBytes`, `have[]` | `path`/`revision`/`revisionId`/`textId`/`lines` (by path), `bytes`, then `offset`, `length`, `text`, `next` (a byte offset, never inside a character). `have` lists content ids the client holds: a text it holds is answered `"have":true` and not sent (R-AUTH-14). Invalid UTF-8 is `"binary":true`, not text. A text over `maxTextBytes` is read in chunks |
| `revisions` | `path` | `total`; `entries` `{revision,revisionId,textId,bytes,lines}` ascending; cursor the last revision number |
| `blocks` | `path` (required: one file) | `total`; `entries` the file's blocks `{id,path,name,signature,first,last}` in file order; cursor an offset |
| `layers` | | `total`; `entries` `{name,items[,label,description,producer]}` |
| `layer` | `layer`, `query{kinds,states,tags,sources,text}`, `count` | `total` (the layer's size), `matched` (only when `count` is true and the layer is within `maxScan`), `scanned`; `entries` the bundle's item `{id,number,kind,title,detail,anchors}` plus the store's `source`, `state`, `tags` and optional `links`, `data` and `detailFormat`. `number` is the item's place in its whole layer (what `READ ISSUE n` names), whatever the filter. Private tags (`hiddenTagPrefixes`) hide an item unless `query.tags` names the tag exactly (R-BB-10) |
| `backlinks` | `key` (required, visible item ID), `health` | `key`, `scanned`, `entries` of `{fromKey,kind}` in reverse-index order, with `health` per entry when requested. Uses the `layer` page limits and `maxScan`. A page can be empty and still have a continuation cursor |
| `link-report` | | `total` and paged `{fromKey,kind,issue[,targetKey]}` findings for the current visible cut. Uses the `layer` page limits. Refuses a whole-document audit whose item, policy and link work exceeds `maxScan`. |
| `events` | `source: index` (default), `from` | The bundle's index events and numeric `from`, `end`, `next`. Continue from `next` until it reaches `end` |
| `events` | `source: store`, `frontier`, `cursor` | Visible unseen events as `eventJson` writes them. `next` is an opaque page token or `null`. Only the last page carries the store's `frontier` |

Outgoing links carry `kind`, `key` and derived `health`, with a `seen` receipt when the target is in scope. The query visibility policy withholds links to known private items and backlinks from private items.
`backlinks` returns `not-found` for hidden and absent targets. Restart a paginated backlink read if `at` changes, since removing a link can move later entries.

Health is `ok`, `stale`, `retired`, `missing`, `elsewhere` or `unversioned`. An attached source index can establish that all of a target's local
anchors are orphaned. A qualified source anchor awaiting placement keeps the item's source status open. The report includes stale, missing and retired
links as required by policy, endpoint layer violations, cycles
and missing required relations. An outside endpoint leaves the relation unchecked. Treat the report cursor as an offset in one cut and restart the
read if `at` changes. For a focused check after a target changes, use `backlinks` with `health:true`.

Store event reads start from an empty frontier unless the request supplies a Fabric `frontier-1` object. Clients that previously used a numeric
`from` for the merged store use the frontier here. Use the same input frontier and `next` as `cursor` across all pages of one read. A page may have
no visible entries and still supply a cursor. Once the final page arrives, retain its frontier. If a page returns `gone` for `cursor`, discard the
incomplete attempt and retry from the original frontier. A late event can then appear before records already seen from another writer. Those records
are still covered by the reader's frontier. A reader that joins reads across stores combines completed frontiers per writer, as defined by Fabric.

If unseen records are unavailable after checkpoint restore or on a store that discarded history, the response is `gone` for `frontier`. Reacquire the
state at a known store frontier before resuming. A reader acquiring state through separate queries can use `info.storeFrontier` from the same store cut.

Store event queries apply `hiddenTagPrefixes` to the current store state, including tags retained by checkpoints. They withhold events for hidden subjects,
links or unlinks targeting hidden items, and changes to private tags. Trusted callers can configure an empty prefix list. An event request cannot override
the server policy. The final frontier covers all records in the cut, including withheld ones. Refresh the snapshot when visibility changes and the client
needs to reconcile items previously withheld or delivered.

**Cursors are places, not snapshots.** The `layer` cursor is the number of the last item examined, `blocks` an offset, `tree` the last name, `revisions` the last number:
items appended between two pages neither repeat nor skip one, and a state change cannot move a page. The set a client pages through is what existed when each page was cut;
`at` tells it whether anything moved.

### Durable lane activity

`activity.touch@1` is written with `makeActivityEvent` and read with `readActivityTouch`. Its payload identifies the actor, conversation,
part and attempt, verb, targets and outcome. Optional section, call, reason and prompting item explain the touch. A source target records the path
and can also name the document, revision or text ID, block and one-based inclusive range. An item target names the item key. The envelope subject comes
from the first target's block, path or item. The event log retains these touches independently of ephemeral presence.

A producer that serves from a published snapshot can also record `sourceDocument` and `sourceVersion` on the source target. The pair names the
provider's opaque document ID and the 40-digit lowercase content ID returned by source publication. Supply a revision or text ID with the pair.
The viewer resolves that exact document version before locating the target. An unavailable receipt leaves the recorded target unavailable even
if another snapshot carries the same revision label. Held follow links and archive pins retain the receipt so they can reopen the same source
after a reload. A provider withdrawal clears the historical source when the selected document is no longer visible.

The `activity` query returns the newest matching touch per writer, part, attempt and section in descending merge order. `selector` accepts
`run` (the writer namespace), `writer`, `part`, `attempt`, `section`, `role`,
`conversation` (the conversation part), `session`, `actor`, `verbs`, and
`document`, `path`, `blockId`, or `item` on the same target. All supplied fields must match, with any of the supplied verbs satisfying that
field. A touch with a hidden subject, prompting item or item target is withheld by both activity and event queries.

The answer reports `scanned` and `truncated`. Each entry has a corresponding opaque content identity in `touchIds`, computed in native code. It uses the event page limit and the policy's scan and response bounds. A store whose
history was discarded cannot reconstruct activity and returns `gone`. On the loopback provider, read the same projection with
`state({name:"activity", selector:{...}})`. The current projection scans retained events within its bound. The deterministic Sub0Perf two-lane
case has 10,000 touches and caps each query at 256 inspected events. The viewer's activity panel uses this projection for Follow and Hold.

### Verified archive provider

Run `npm run serve -- --archive DIR` over a verified directory archive and open the local viewer with `?archive=1`.
[The server](#the-server-and-its-sessions) verifies the archive and folds its events into a native Store at its first request. The browser sends `manifest` and `changes` over the shared envelope. `changes` uses the same
event page tokens and visibility rules as `query-1`. The transport carries the final `frontier-1` JSON as a string to preserve 64-bit Lamport values.
The server holds the one archive it was started with. Restart it to open another.

To include source, pass a bundle from `sub0canvas snapshot` with `sub0canvas scope archive ROOT SCOPE DESTINATION --snapshot FILE`.
The archive verifies every captured turn and text ID, and includes the source projection in its manifest. The projection carries source, revisions and
blocks. Store events remain the authority for policy-filtered activity. The document version is its content ID.

### Pins

A provider with a source scope offers a **pin** of the cut it shows: in `manifest`, and in the last page of `changes` as the cut advances. A pin is the
base64url, without padding, of `{"v":1,"scope":..,"document":"source","sequence":..,"version":..,"frontier":{frontier-1}}`. A client keeps it as
bytes. `sequence` is the source document's content id, `frontier` the events of the cut, and `version` a content id over what the cut showed: the source,
its layers, its events and which of them were hidden, by subject or by what they name (a link's target, an activity's targets).

Send `pin` with `manifest`, `changes`, `state`, `document` or `transcript` to read that cut instead of the tip: later events and publications are not in
it, and a growing text is no part of it (`live` refuses a pin). It holds after the server restarts, and an archive of the same history opens it too.
The pin is refused, with `field` `pin`, rather than shown differently:

| code | when |
| --- | --- |
| `gone` | not a pin of this source scope, or the records or source version it names are no longer retained (the scope was removed or sealed away) |
| `not-available` | the records are there, but what the cut would show has changed: something in it is now hidden |

The viewer takes a refused cut off the page, and shows it again if it can be shown as it was.


### Shareable viewer context links

Use **Link to this view** in the viewer, or construct a URL fragment with standard URL parameter encoding. A link to the included demo can look like
`index.html#document=attempt-1&turn=2&block=b4`. Keep the viewer URL and its bundle or provider selection when sharing a link.

| Fragment parameter | Meaning |
| --- | --- |
| `document` | The exact document name, which is the attempt folder path inside the opened bundle. The root document is named `(attempt)`. |
| `turn` | A nonnegative turn number. Without a turn, the viewer opens the document's latest available turn. |
| `file`, `block` | An exact file path or live block ID at the turn. When both are present, the block must belong to the named file. A retired or merged ID is unavailable. |
| `item` | A visible layer item encoded as `layer#id`. Encode the `#` separator as `%23` in the URL. It can be combined with a block to show the item alongside the block inspector. |
| `centre` | Optional layer pane or `code`. For an item link, the default is its layer. |
| `pin` | The opaque [pin](#pins) supplied by the provider, preserved byte for byte after URL decoding. |
| `sourceDocument`, `sourceVersion` | The provider receipt for a historical source inside a pinned cut. An unavailable receipt leaves the requested source closed. |

The viewer reports missing or unauthorized targets without selecting a substitute. Local links need the same bundle or folder open.
A live turn can receive a same-turn update. To share an exact publication and frontier, use a [pin](#pins). A bare
frontier lacks the source identity needed to reopen a cut. The older positional hash remains an in-session navigation form.

### Document-qualified source anchors

A layer item can include a `sourceAnchors` array alongside its local anchors. Each entry has a `document` ID and a `source` object with the
observed path, revision, optional quote and surrounding text, and optional position and block ID. Snapshot, query and scoped reads carry the
same address. The resolver can follow block identity inside the origin document. For a different document it searches the named file using the
quote and context. Scoped placement grants no edit authority. The browser displays the origin with the published location, an orphan status,
or an unavailable placement.

### Scoped document layers

An indexed live source scope and a verified archive offer `layerCut` alongside the source references in the manifest and the final `changes` page.
The cut contains `{document,sequence,version,layers}`. The document and sequence name the exact source publication. The version identifies its
authorized layer projection. A reader sends its current `layerVersion` with `changes` to skip retransmitting the same projection. A changed cut
replaces all previous scoped layers. A null cut withdraws them. If the projection exceeds the query response limit, the provider withdraws it
and reports `layerProblem`. Source documents remain available on their own.

In live, archive and offline replay cuts over one document, an item with qualified anchors carries a parallel `sourcePlacements` array.
The selected source scope names the receiving identity space. The route's `source` ID is a transport slot. Each placement is a native
resolution derived read-only from the exact publication. It can use live block identity only for an anchor from that scope. A null entry
means placement is unavailable, including when the work allowance is exhausted. Each cut allows up to 2,048 resolutions, 32,000 fuzzy
windows and 32 MiB charged for scanned text, quote context and block records. Prepared text is shared across anchors. Multi-document
publications require an explicit receiving document binding.

Records from the source scope and its descendants supply items. Root policy can hide those items, including through private tags written in
another scope. The verified archive uses the retained related records for the same visibility check. Scoped links require visible endpoints in
the scoped item set. Flat source publication bundles still carry files and blocks only. The viewer overlays the authorized layers onto the latest
turn when the publication contains one document, sharing its source and block indexes. A session pin keeps its source position and drops its
old layer projection when the cut changes. Historical activity source reads retain their original source receipt and source-only contents.

Offline export carries the same projection for the verified archive tip. The replay reader checks its source reference and can display it offline.
Layer ownership across multiple documents needs an explicit binding, and large layers are not delivered in windows yet ([front-door brief](sessions/canvas-front-door.md)).

### Live scoped event provider

For a live managed directory root, run `npm run serve -- --live ROOT` and open the local viewer with `?live=1`. Each completed cut uses two matching segment inventories and their byte lengths.
The admission lease covers byte capture, so sealing and removal cannot replace those files during capture. Active writers can continue appending.
Parsing happens after releasing admission. Only complete log records are folded. Idle polls reuse the previous cut without a lease, and changed
cuts reparse only changed segments. The server currently rebuilds its native Store when the inventory changes.

The viewer lists visible event changes. A live cursor is revalidated against the current cut on every page, including after a tag changes visibility.
The viewer drops its previous event list when a completed cut advances and has no visible changes. Use receipts with the same configured provider.
For source in the live viewer, give `--source-scope SCOPE`, the scope whose source is served.
Publish each ordinary snapshot bundle with `sub0canvas scope publish-source ROOT SCOPE SNAPSHOT`. It prints the projected content ID. The
provisional directory binding writes the source-only body before appending a `source.snapshot@1` reference to the scope's reserved writer segment.
A repeat of the current projection keeps the same head and writes no duplicate record. The live provider indexes the selected scope from each
changed event cut. Manifest and completed changes advertise its head, while exact reads can retrieve any retained sequence from that scope.
The `source/SCOPE` control subject governs visibility for the entire index.

Sealing and archiving copy the source bodies named by the scope's publications and verify their source projections. The archive serves its own
scope's indexed head and retained sequences. One bundle can also be archived explicitly with `scope archive --snapshot`. The indexed head
takes precedence when both are present. The publishing command scans its reserved segment when it opens it ([DECISIONS.md](DECISIONS.md) section 9).
The body and log writers flush to the operating system. Archive
installation is the durable capture path described in [capture and lifetime](sessions/capture-and-lifetime.md).

### Live text channels

Give `--feeds DIRECTORY` with `--live`: a trusted directory outside the served checkout and the managed event root. The provisional local development binding uses one `feeds.json` index. Publish the index by atomic replacement.
A missing index means no live calls. An example entry in the index array is:

```json
{
  "key": "run/part/attempt-1/call-1",
  "label": "Planning",
  "subject": "control/run/part/attempt-1/call-1",
  "phase": "thinking",
  "thinking": { "file": "call-1-thinking", "start": 0 },
  "usage": { "used": 25, "limit": 4096 }
}
```

The call key is stable. The `subject` identifies the store item whose hidden tags govern the feed, including when that item arrives after streaming
starts. The provider also checks the call key against the same policy. A hidden feed is omitted from the manifest and final changes page, and an exact read
fails as unavailable. The provider resolves channel files from the index and applies the current native visibility policy.

Publish `waiting`, `thinking`, `answering` or `ended`. Both channels and usage are optional. Channel filenames are single lowercase ASCII components with digits,
hyphens and underscores. Append complete UTF-8 characters to each channel file. For retention, write the retained suffix to a new name and publish its
absolute byte `start` along with the new filename. Keep the previous file available for reads already in flight. An ended feed may include
`record: {document, layer, key}` where the record key equals the call key. The viewer can open that record directly from the provider. It can also navigate to a matching item already present in the document.

`live` takes the feed `key` and an `offsets` object with optional nonnegative `thinking` and `answer` byte positions, starting at zero.
It reads at most 64 KiB per channel, trims the page at a UTF-8 boundary, and reports `more` if bytes remain. When requested bytes have been shed, the
response names the first retained offset with `cut: true`. A request inside a character or beyond the current channel fails explicitly.
The index is capped at 64 KiB and 128 declarations. The browser limits itself to four concurrent feed reads per poll and retains confirmed offsets across
temporary failures. No source document is required to render an active feed.

### Saved transcripts

The provisional native handoff uses a `control` layer item with kind `transcript`, the same key as the live call, a title, and one or both
of `data.thinkingTextId` and `data.answerTextId`. The IDs name immutable UTF-8 bodies in the managed root's `.bodies` store. Include those
IDs with `scope archive --body ID` to keep them with the sealed publication. The control item supplies the authorization for both bodies.

The native provider's `transcript` operation takes the control item key. A request without offsets returns its title and version. Supply
`offsets: {thinking, answer}` to page from confirmed byte positions, with omitted positions starting at zero. The provider verifies each body's
content identity before serving it, accepts bodies up to 32 MiB, and returns up to 64 KiB per channel at UTF-8 boundaries. The response reports
`more` while text remains. The two channels are always read from one record version. A hidden or unknown key returns `not-found`.
An unavailable or damaged body returns `not-available` naming the affected channel.

From an ended feed, **Open saved transcript** opens the recorded text from byte zero, including any bytes omitted from the live stream.
**Read more** extends the same record version. The viewer checks an opened record against each new completed cut and clears the shown text if
the record changes or becomes unavailable. The URL hash carries `transcript=<control item key>` and can reopen the record on the same provider,
including an archive whose source document is absent. Producer capture and automatic body reachability remain follow-up work.

### Offline archive replay

Export a verified archive to a replay folder with `sub0canvas scope replay ARCHIVE > replay-folder/canvas-replay.json`. Open `index.html` directly
from disk and choose **Open folder** for that folder or **Open files** for the export. The provisional `canvas-replay-1` file carries the archive
publication ID, its verified source entries, and an ordered list of visible activity touches with their native content IDs. The exporter applies
the live query's visibility policy to the final archive store state. It exports source and activity, with a 64 MiB output limit.

Choose a lane to step through its own sequence. **Next turn** skips to the next distinct source turn with a resolvable touch in that lane.
**Play** advances that lane at a fixed review pace. The viewer looks up the recorded revision or text ID, and reports unavailable source when
the archive omitted it. A replay bookmark names the publication and touch ID. Reopen the same replay folder to resolve it after reloading the page.
Regular attempt folders open through the same file picker. An indexed archive also exports its older source projections. The optional `sourceVersions` array names the exact provider source receipts in order, first
for `entries` and then for each `history` bundle. Replay uses a touch's recorded source receipt when present, then resolves its revision or text ID inside that bundle.

The **Saved transcripts** selector opens captured text offline through the same paged reader as the live viewer. Export includes visible control-item
metadata and each referenced, verified UTF-8 body once, keyed by content ID. A record whose archive omitted a body stays listed and reports that the
saved text is unavailable when opened. Private transcripts and bodies referenced only by private transcripts are withheld. The combined replay and
transcripts share the 64 MiB export limit. A transcript bookmark carries the archive publication and the saved key, including for exports with no activity
or source. Replay of a complete native two-lane capture fixture remains follow-up work.

## 3. Bounds (R-AUTH-1)

A response is bounded three ways, all policy: a page of at most `limit` entries; a page that stops adding entries once the response reaches `maxResponseBytes` (the first
entry is always added, so one entry over the cap, such as an item with a huge `detail`, goes alone: the bound is the cap plus one entry); and at most `maxScan` items or records examined by `layer` and store `events`. A filtered page can stop early and still supply the next position. `QueryStats::visited`
counts path steps and entries for `tree`, the file's blocks for `blocks`, items examined for `layer`, and records examined for `events` (section 9). Asking for one folder never visits another.

## 4. Texts by content id (R-AUTH-14)

`textId` is the git blob id of the text (`contentId`): two paths with the same content share one id, and an id never changes meaning. A client keeps what it has seen, sends
`have` with a `file` request, and is sent only texts it lacks. `tree` and `revisions` carry `textId`, so the client knows what it holds before asking.

## 5. The policy (data)

`QueryPolicy`, from JSON (`parseQueryPolicy`) and reported by `info`:

```json
{"tree":{"default":500,"max":2000}, "blocks":{"default":200,"max":2000}, "layers":{"default":100,"max":1000}, "layer":{"default":50,"max":500},
 "events":{"default":200,"max":2000}, "revisions":{"default":50,"max":500}, "maxResponseBytes":1048576, "maxTextBytes":262144, "maxRequestBytes":65536,
 "maxHave":1000, "maxScan":100000, "unknownFields":"echo", "hiddenTagPrefixes":["private/"]}
```

Every member is optional; an unknown member, a zero size or a default above its maximum is an error naming the member.

## 6. Unknown members

`unknownFields` decides what a request member this version does not know gets: `ignore` (answered as if absent, byte for byte), `echo` (the default: answered, and the names
listed, at most 16, each clipped to 64 characters, in the order they came; a member of `query` is named `query.<name>`), `reject` (error `unknown-field` naming the first).
`echo` is the forward-compatible default: a newer client can see what an older server dropped.

## 7. One projection (D11, R-AUTH-17)

`lib/src/projection.hpp` is the one definition of how a block, a block event, a layer item (its members) and a file reference (`revision`, `revisionId`, `textId`) become
JSON. `layeredJson` (the bundle, `layered-doc-1`) and the query answers both write through it, so a field added there reaches both and the bundle is "every query answered at
once". The test proves it on every turn of every mock attempt (`fixtures/mock`, 32 turns): the document is rebuilt from the snapshot, then the tree is walked and every file
and text read by content id, every file's blocks, every layer's items and the events from `eventsFrom` read back **through the queries alone**, and each equals the
snapshot's, member by member. Older flat producer items gain the store's `source`, `state` and `tags` in queries. A store-backed snapshot and layer query write the
same full item members when their selection agrees. Block-identity events carry the same facts as the bundle's `retired` list.

## 8. Limits of this slice

* `layer` filters restate the store's own rule (`Store::items`) over the request's lists, so a page costs its scan; a test checks the two agree on a battery of queries. A
  store-side index by layer, kind, state and tag (the store files were out of scope) would make a selective filter cost its matches.
* The document holds the texts it is given, by content id, for every revision: a server over a real repository would back `text` by git (the id is git's own blob id).
* A file removed or renamed is not modelled: `addRevision` only adds.
* Single-threaded: the process that owns the document serialises writes and reads.

## 9. The K0 budget (docs/K0.md)

Expanding a 1,588-file folder in 50 ms needs a listing the page can parse and render in that time. Measured (`query tree flat 1588 files`, deterministic): 142 bytes per file,
225,657 bytes for the whole folder in one page of 2,000, or four pages of at most 500 (71,172 bytes the first, 226,172 over all four); 1,589 nodes visited. The same 1,590 files
in 159 folders of ten: 11,765 bytes for the folder of 159 folders (160 nodes), 1,552 bytes for one folder of ten files (12 nodes). The page that windows a long list asks
for the rows on screen: a layer page of 50 costs 50 nodes and about 14 KB at item 4,000 as at item 0. Timing rows (local) are in `perf/baselines`. The client's cost to parse
and render a page is V1a-page's to measure against K0.

## 10. The Git-backed source

Status: decided (2026-12-07). The pinned Git browse session answers `query-1` from a repository without loading
it: one pin per view, a commit resolved when the view opens or the [worktree](GIT_SOURCE.md#the-worktree-view). It differs from the in-memory document
only where reading less demands it. The table says what a commit's view answers.

| | answer |
|---|---|
| `at` | `{"revisionId":<the pinned commit>}`; it never changes within a session |
| `info` | `ops` (`info`, `tree`, `file`, `blocks`), `policy`, the source's `maxFileBytes`, `revisionId`, `backend`, and `stats` (`gitCommands`, `oidReads`, `pathReads`, `entriesListed`) |
| `tree` | the order and `d:`/`f:` name cursors of section 2. A folder is `{name,kind:"folder"}`: its counts would walk the subtree, so they and the answer's `folders`, `files` and `filesBelow` are left out, which means unknown. A file is `{name,kind:"file",textId,revisionId}`: `revisionId` is the pinned commit. `bytes`, `lines` and a `revision` number would read it and are left out; `file` gives the size |
| `file` | by `path`, or by a `textId` this session has issued (any other id is `not-found`, so a request cannot read past the pinned commit), in `maxTextBytes` chunks, with `have` honoured. The answer carries `textId` and `bytes`. Binary is decided over the whole file (a NUL or invalid UTF-8) and answered `"binary":true` with no text; a file over the source's `maxFileBytes` is `"oversized":true` with its `bytes` and no text |
| `blocks` | the entries of section 2 plus `reference` (the copyable address at the pinned commit) and the answer's `textId`. A view-only target (a CMake command) is marked `"fold":true`: its id is not a block id and never appears in an event or an anchor. `language` and `support` are given when no tree-sitter grammar reads the file. A binary or oversized file answers no entries and the same flag. The ids belong to this revision's outline; following a block across revisions is the revision index's job |

A path the commit does not have is `not-found`; an object this clone does not hold is `not-available`; a request that names a `revision` is `bad-request`;
every other operation is `not-available`. The worker keeps a few parsed files by `textId`, so `file` then `blocks` reads once. A client may cache a text by
`textId` and blocks by path and `textId`. `textId` is the repository's own blob id, which for a SHA-1 repository is what `contentId` computes. A working tree's file past `maxFileBytes` is
never read: its `textId` is `unread-<size>-<time>`.

### The server and its sessions

`sub0canvas serve --repo NAME=DIR...` is the one process behind the viewer. It reads one request object per line on standard input and writes one
response per line ([order](#order-of-answers)), routing by `schema`: `session-1`, `query-1`, `review-1` ([AGENT_REVIEW.md](AGENT_REVIEW.md)) and `canvas-event-provider-1`, all in the
envelope of section 1. It reaches only the repositories it was started
with, and a client names one, never a path. The local server passes it the repositories it knows and the event sources of its own command line. A client holds a session; the session holds its views; a `query-1` or `review-1` request names both, and a review is that of the view's
repository.

`--as person/<name>` (or `agent/<name>`) says who the server acts for: the transport vouches for it, and a request cannot name another. Without it the
server reads and changes nothing, and answers a command and a review `not-offered`.

| `session-1` | request | answer |
|---|---|---|
| `open` | | `session`, `repos` (the names) |
| `view.open` | `session`, `repo`, `pin` (a revision, default `HEAD`, or `worktree`), `backend` (`cli`, the default, or `libgit2`) | `at`, `view`, `info` (the view's `info` answer). `not-found` for an unknown repository, `not-available` when it cannot be read at that pin |
| `view.close` | `session`, `view` | |
| `close` | `session` | its views close with it |
| `fold` | `request`: one folding request ([FOLDING.md](FOLDING.md)); with `session` and `view`, a root fold over that view's repository, with no `documents` | `result`. Writes no files. Without a view it reads none and needs no session; with one it reads the files the view shows |
| `presence` | `session`, `view`, and where this session is: `path`, optionally `from`, `to` (lines) and `ttl` (seconds, at most 30). No `path`: nowhere | `expires` |
| `peers` | `session`, `view`, optionally `path` | `peers`: each `{actor, source, path, expires}`; `source` `presence` (another session of this server, with `from` and `to` when it gave lines) or `claim` (a live [claim](BACKBONE.md) in the review log by another actor, with `kind`, `target`, `mode`; none on a hidden item). `claimsProblem`: why the log could not be read, `peers` then holding the sessions alone |
| `commands` | `session` | `commands`: each `{id, schema, op, class, confirm: {title, show}, available}` |
| `prepare` | `session`, `view`, `command`, `requestId`, `request` (the request about to be made) | `confirmation`, `expires`, `summary: {title, show}` ([AUTHORING.md](AUTHORING.md) section 3) |
| `edit` | `session`, `view` (of the worktree), `requestId`, `confirmation`, `path`, `base: {textId}`, `ops` | `at`, `path`, `textId`, `rebased`, `event: {writer, lamport}` |

Presence is what each session last said, held in the server's memory: it ends after its time to live or with its session, and is never an event of a log
(a store takes no `presence@1`). It reaches the sessions of one server; claims are how an actor elsewhere is seen. Both need a server started `--as`.
The viewer of a working tree tells its open file (and the lines being edited) and lists who else is here.

`edit` changes one file of the worktree. `base` is the `textId` the client read. `ops` are all of one kind: `{op: "replaceLines", from, to, with}`
(lines of the base text; `to` one below `from` inserts) or `{op: "replaceText", quote, with}` (a text that occurs once). When the file has changed since
the base, the changes are carried over what changed unless they meet it. The edit is recorded in the actor's private store before the file is written
([VIEWS.md](VIEWS.md) section 8); `written: false` says the file changed in between and was left. `replayed: true` answers a request done before, and its
`written: false` says the file no longer holds that text. A write recorded by a process that ended before making it is made at the actor's next edit
in the same log, if nothing has touched the file since; `recovered` names those files. One lock of the clone orders the writes of every server; another
program saving the file in the instant between the last look at it and the replacement is not seen, and the replacement keeps a file's permissions but not
its owner, extended attributes or hard links. Refusals
change nothing: the gate's (`confirmation-required`, `confirmation-stale`, `request-id-reused`, `rate-limited`), `stale-base` (a text this document does
not know), `conflict`, `not-found` (the file, or the quote), `ambiguous-address`, `not-editable` (a commit's view, a binary or large file), `quota`.
Creating, deleting and renaming files are not commands yet.

The event sources are the ones it was started with: `--archive DIR` (a verified scope archive) and `--live ROOT` (a managed scope root, with
`--source-scope` and `--feeds`). A `saved-view-1` request is the [catalog](VIEWS.md#publication-and-delivery)'s, when the server was started `--views`. A `canvas-event-provider-1` request needs no session; `source` (`archive` or `live`) names which, and
may be left out when there is only one. An archive is pinned for the process's lifetime.

The process holds at most 16 sessions and 8 views and closes the one used least recently to make room. A request that names a session or view it does
not hold is `not-found` with `field` `session` or `view`: the client opens another, at the commit its `info` named. A view of another session is not
found either.

#### Order of answers

Without `--workers` each request is answered before the next is read. With `--workers N` (1 to 16) a slow request does not hold those behind it: an
answer is written when it is ready, as `<n> <answer>`, where n counts the request lines from 1. The client's `id` plays no part, as it need not be
unique. The `query-1` requests of one view run in the order read, one at a time; so do all requests that change what the server or a repository holds
(`session-1` other than `fold`, `review-1`, `canvas-event-provider-1`, `saved-view-1`). A `fold` of the documents it carries waits for nothing; a `fold`
over a view waits as a question to that view does. Between those there is no order: a
client that needs one answered before another (a `query-1` before the `view.close` of its view) waits for it. At most 64 requests and 16 MiB of them
wait; past that nothing more is read until one is taken.

Over HTTP the local server (`tools/serve.mjs`) forwards: the body of `POST /rpc` is one request and the response body is the answer, with status 200
for every answer of the protocol, refusals included. The bridge reads neither and holds no state of its own; it starts `serve` with four workers.
