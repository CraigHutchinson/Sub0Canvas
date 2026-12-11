# Canvas view definitions and sessions

Status: partly built (2026-12-07); section 8's channel and section 7's peer patches are not. This is the one home for the idea; the mechanisms it rests on are described
where they are built and are linked, not copied.

The owner's idea (2026-11-24, verbatim): "a canvas view/observer could be pinned or unpinned. A pinned view is at a base revision for consistent editing
without external async change events, while unpinned is a view on latest and refreshing a view contains the delta of changes in a brief, elided,
compacted, full form depending as option. So it's possible to have a tip workflow or a pinned workflow. Having a channel to get live events published
on the unpinned view could also be valid consideration for example the app/Web live viewport viewer."

What exists already: views as pure functions of the store ([BACKBONE.md](BACKBONE.md) 3.6, A14), subscriptions with cursors ([BACKBONE.md](BACKBONE.md) 3.4,
`inbox.hpp`), stale-base rebase in `applyReply` (`ApplyOptions::baseRevision`, `canvas.hpp`), the anchor resolver ([BACKBONE.md](BACKBONE.md) 5.1, `resolver.hpp`),
live views over SSE ([AUTHORING.md](AUTHORING.md) 3.1), the query layer's `at` positions, cursors and `events` op ([QUERY.md](QUERY.md), landing with V1a-q),
and the backlogged actor views, scratch revisions and viewpoint clones ([sessions/canvas-source-addressing.md](sessions/canvas-source-addressing.md)).
This document adds one concept that ties them together: **the pin state of a view**.

## 1. The model

A **View** is an observer of one document. It holds:

| field | what it is | built on |
|---|---|---|
| `pin` | `pinned` (at a base position) or `unpinned` (follows the tip) | new |
| `position` | the `at` tuple it was last computed at: `generation` (canvas revisions; per-file revisions for a canvas), `indexEvents`, `storeHead` (lamport), `storeEvents`, and the record's `frontier` (which events it saw). Pinned: fixed until re-pinned. Unpinned: where the last refresh left it | QUERY.md section 1, inbox positions (lamport) |
| `scope` | a query: paths, blocks, layers, states, actor (`writers`); the same `SubscriptionQuery` an inbox uses | `inbox.hpp`, BACKBONE.md 3.4 |
| `detail` | the default delta form for a refresh (section 3) and the rendering budget (items, characters, folded or whole) | A14, R-AUTH-1, `foldedView` |
| `owner`, `id`, `parent` | the actor holding it, its identifier, and the view it was forked or re-pinned from (lineage) | actor views (source-addressing brief) |

A view is **data**, recorded like a subscription (events folded into store state, so replay gives the same views), never a live object in the core. The
library stays pure: "pinned" means "computed at a fixed position", and "unpinned" means "the caller asks again with its last position". Push is the
edge's job (section 4).

## 2. The pinned workflow

**Reading.** Every read through a pinned view (folded view, READ SYMBOL, layer page, inbox) is answered at the pinned position: files at their pinned
revisions, the store folded to the pinned lamport. Two reads in one turn always agree, whatever other actors do meanwhile. No change event is ever
delivered to a pinned view; nothing it holds moves.

**Editing.** An edit carries the view's position as its base: `applyReply` with `ApplyOptions::baseRevision` (and later a per-path revision set). The
canvas rebases it over what changed since where lines do not overlap, and refuses it, naming the other actor and revision, where they do (MOCK_SQUAD.md B8,
R-CAN-4). Store writes (item puts, claims) are checked against current state at commit time, as `checkClaim` does; a refusal names the holder and expiry.
Per the source-addressing brief, an address resolves inside the view's editable ranges and pending changes first; a match elsewhere never widens it.
Accepted edits do not move the pin: the view now has **pending work** over its base (a scratch revision), visible to its owner only until it lands.

**Learning what moved, undisturbed.** A pinned view may ask, when *it* chooses, `since`: a brief summary (section 3, form `brief`) of the changes between
its pin and the tip within its scope, e.g. "3 files changed in scope, 1 overlaps your pending edit (`parse.cpp:parseExpr`, by worker-2 at r14)". It is
never pushed and never changes the view. This is the stale-base inbox MOCK_SQUAD.md section 4 question 5 asks for.

**Re-pin operations.**

* **advance**: move the pin to the tip (or to a named position). Pending work is rebased; the result is a **rebase report**: what landed, what was
  refused and why, plus the refresh delta (section 3) for the view's scope. Anchors the view holds (issues, notes, visible ranges) are re-anchored by the
  resolver: `editable` ones stay editable; `moved` ones are shown as probable and lose edit authority until re-read; `orphaned` ones are listed.
* **fork**: clone the view at its pinned position into a new view with its own id, actor or session, scratch history and newly issued addresses,
  recording parent, position and a manifest fingerprint (the viewpoint clone in the source-addressing brief and the backlog's "revision-pinned viewpoint
  clones"). Addresses issued to one branch are refused in the other.
* **unpin**: become a tip view; the first refresh is the delta since the old pin.

## 3. The unpinned (tip) workflow and refresh forms

An unpinned view is answered at the tip. **Refresh** returns the delta since the view's position, then moves the position to the answer's `at`
(acknowledge, as `acknowledge` moves an inbox cursor: only when the reader says so). The form is an option, per refresh or as the view's default:

| form | contents | for | typical cost |
|---|---|---|---|
| `brief` | counts and keys only: files, blocks and items changed, by kind and actor; the new position | a model's turn header, a status line, `since` on a pinned view | tens of tokens, independent of edit size |
| `elided` | each changed region with a little context, unchanged stretches elided as `... (n lines)`, the same fold markers as `foldedView` | a reviewer skimming; a worker deciding what to READ | proportional to changed lines, bounded by the budget |
| `compacted` | net change per block (or per item): many edits to one block merged to its before and after (or a single diff); intermediate states and reverted edits dropped; item events folded to latest state, as an inbox's `items` are | the default for agents: the delta that matters, once | proportional to blocks touched, not events |
| `full` | every event since the position in merge order, and every intermediate edit | audit, replay, a viewer patching its own state | proportional to events |

The forms nest: `brief` is the header of `elided`, `compacted` and `full`, so a reader can always stop early. Each obeys the view's budget (A14): when it
does not fit, it degrades towards `brief` and returns a cursor for the rest, never a truncated diff without saying so. This is the token-efficiency rule
(R-AUTH-1, "a view is bounded by attention, not by the data", AUTHORING.md section 2) applied to time: a refresh costs what changed in scope, not the
document. `brief` and `compacted` are an inbox (`{items, events, upTo}`) rendered two ways; `elided` is a folded view of the changed blocks; `full` is the
query layer's `events` op filtered by scope.

## 4. The live channel

An unpinned view may open a **channel**: the query layer's `events` op as a stream (SSE through the bridge for a page, JSON lines over stdio for an agent;
AUTHORING.md section 3). The channel's position is the view's cursor, so it is **replayable**: a reconnect resumes from its last position, and a position
older than the events held answers `gone` and the client falls back to a refresh. **Back-pressure**: the server never queues without bound; a slow
reader's pending events are **coalesced** into one `compacted` (or `brief`) delta per key, and the stream says it did so. The web viewport viewer is the
first user: each event names the item key, block id or path it touches, so the page patches only those rows, and nothing the reader holds moves
(AUTHORING.md 3.1, R-AUTH-12; the K0 row "an event from another actor while reading", [K0.md](K0.md)). **Pinned views get no channel**; asking for one is a
refusal naming the pin.

## 5. How it composes

* **B1 store events**: positions are lamport values; a pinned store read is replay up to the pin (or a checkpoint plus the events to it).
* **B2 inboxes**: one subscription per view; its cursor is the view's position. Per-writer cursors (owed to V1) matter more here, since a tip view must
  not miss a late event below its cursor.
* **B3 claims**: claims are always checked at the tip, even from a pinned view; a pinned view may hold claims, which is what makes editing at a base safe.
* **B4 resolver**: re-pin and unpin re-anchor everything the view holds; authority follows the resolution (`editable` or not).
* **Sub0Squad's loop**: a **worker is a pinned view per turn**: pinned at turn start, edits rebased on submit, `since` brief at the next turn's start,
  advance between turns; a retry is a fork of that turn's view. A **reviewer or portal** is an unpinned view, with a channel when it is a page.

**Requirements** (adopted in [REQUIREMENTS.md](REQUIREMENTS.md), "Pinned and unpinned views, sessions"; `R-VIEW-` was already taken by folded views, so `R-PIN-`):

| id | requirement |
|---|---|
| R-PIN-1 | Every read through a pinned view returns the same bytes until the view is re-pinned, whatever is written meanwhile. |
| R-PIN-2 | An edit through a pinned view is rebased over non-overlapping changes since its base, or refused naming the other actor and revision. |
| R-PIN-3 | `since` on a pinned view returns a brief within its scope and changes nothing; a pinned view never receives pushed events. |
| R-PIN-4 | Advance returns a rebase report, and re-anchors held anchors with authority following the resolution. |
| R-PIN-5 | A fork records parent, position and fingerprint; addresses issued to one branch are refused in the other; a mismatched checkpoint is reported. |
| R-PIN-6 | A refresh in any form, applied to the view's old state, gives the view's new state (compacted and full agree on the end state). |
| R-PIN-7 | A refresh's cost is proportional to the changes in scope; `brief` is bounded independently of edit size. |
| R-PIN-8 | A channel resumes from its position without loss or duplicate, coalesces under back-pressure and says so, and answers `gone` past what is held. |
| R-PIN-9 | Views and their positions replay from the log to the same state. |

**Mock-squad scenarios to prove it**: two workers pinned at r10 in one file, disjoint blocks, both land (B8 extended); overlapping edits, the second
refused with actor and revision, both scratch histories kept (B14); a pinned worker's `since` brief names the overlap without moving anything; advance
with a moved block re-anchors the issue as `moved` and refuses an edit until re-read; fork a stuck turn, advance the original, edit both, integrate one
(the viewpoint-clone receiving case); a tip reviewer refreshes in all four forms over the same history and every form reaches the same end state; a channel
dropped mid-stream resumes; a slow channel under a 200-event burst is coalesced.

**Built in the mock squad (MS5, 2026-11-24)**: `b8-pinned-workers-land` (two workers pinned at r1: one lands, the other's disjoint edit lands rebased, its overlapping edit is refused naming the first worker and the revision with the hunk kept; `since` changes nothing; `advance` refuses the kept hunk again and moves the pin; the redo lands) and `b14-tip-worker-four-forms` (a pinned worker lands two edits; a tip worker refreshes in `brief`, `elided`, `compacted` and `full` with an acknowledgement, and a last refresh is empty), R-CONS-8 and R-CONS-9, [MOCK_SQUAD.md](MOCK_SQUAD.md) section 4. Still to build from the list above: advance with a moved block, fork a stuck turn, a dropped channel, a slow channel.

**Metrics and budgets** (deterministic counters in `perf/metrics.json`; timing local only): `brief` tokens per refresh (budget: under 100 regardless of
edit size); `compacted` tokens relative to `full` on the S0 edit stream; events visited per refresh equal to events in scope (as `InboxReader`); a pinned
read at an old position under 10 ms with checkpoints (SCALE.md budgets); advance with rebase plus re-anchoring of 2,000 anchors inside the resolver's
existing 10 ms budget; channel event to painted patch inside K0's 50 ms row.

## 6. Decisions on the open questions (2026-11-24, by judgment; the owner may revise any)

Each decision names its extension point, so a later change is a policy or an implementation behind a seam, not a rewrite.

1. **The pin is the set of texts read.** `Pin{texts}` maps each path in scope to the content id of its text and the revision it had; a path with no entry
   is absent (born after the pin). The content id is what survives a restart; the revision says where the file's history starts while the canvas still
   numbers it so. A pinned text the canvas no longer holds is refused as `gone`, never replaced by another. *Extension:* a fork may pin any set.
2. **A pinned view reads its own pending edits (a scratch overlay), labelled.** Reads return base plus the session's uncommitted edits, each overlaid region marked; `overlay=off` returns the
   pure base. *Extension:* the overlay is a `ScratchLayer` interface; the first implementation is the session's own edit list.
3. **`compacted` merges by block identity only.** Cross-layer folding of item events is a policy field (`compact.by = block | block+item`), default `block`. *Extension:* a data policy.
4. **`since` is pull by default.** A view option `notify = none | flag` may deliver a content-free "you are stale" flag on the session channel; the default is `none`, and a pinned view never
   receives content unasked. *Extension:* the option exists in the schema from the start, the `flag` delivery can arrive with sessions.
5. **Views persist as part of a session** (section 7). A session's views are events in the per-writer log (durable, replayable, like subscriptions) in server mode; a single-user local run may
   keep them in the user state directory. *Extension:* a `ViewStore` interface with the log-backed store first; the user-directory store is a second implementation proving the seam.
6. **Advance lands what it can and reports the rest** (as `applyReply`'s partial mode does), per operation; `atomic` stops at the first refusal and applies nothing. *Extension:* the mode is a
   request option; the report shape (applied, refused with holder and revision, moved anchors) is the same either way.

## 7. Sessions and server-side containment of many users

A client does not hold views directly: it holds a **session**, and the server contains many sessions. This is the foundation; the multi-user features that sit on it can arrive later
without changing it.

* **Session**: `{id, actor (a WriterId), views[], pending edits, presence, created, last seen, limits}`. Everything a client does (open a view, pin, advance, edit, subscribe) is a request
  inside a session; a session is resumable by id after a disconnect and expires by policy.
* **Containment**: the server (the `serve` process, behind the query protocol's transport) owns a **workspace** of sessions. A session sees other sessions' *published* state (committed
  events, claims, notes) and never their pending edits or pinned overlays; per-session and per-actor quotas (views, pending bytes, subscription count) are a data policy. The transport supplies the
  identity (the actor) and a capability list; the library never authenticates.
* **Persistence**: durable session state is events in the actor's own log segment (section 6, decision 5); ephemeral state (presence) is never logged durably.
* **Presence and peer patches (planned, not in the first version)**: when several sessions view the same region, each view may ask to see **peers**: other active edit cursors and their
  in-flight patches, shown as overlays and coalesced like the live channel (section 4). Presence is an ephemeral event kind (`presence@1`: view, range, optional pending patch,
  time-to-live) carried on the unpinned channel only; two overlapping pending patches are shown as a conflict view before either commits, and a soft claim (presence) can be promoted to a hard
  claim (B3) by a policy. Pinned views see peers only when they opt in, because peers change what the view means.
* **First version**: sessions with their views, isolation and quotas, durable view state, per-session cursors, and `since`; no presence, no peer patches.
* **Presence is built** (`presence.hpp`: `PresenceTable`, a `PresenceProvider` over lines of a file, at most 30 s) and `serve` answers it with live claims
  ([QUERY.md](QUERY.md#the-server-and-its-sessions)). Pending patches in presence, the conflict view and promoting presence to a claim are not.
* **Extension points** (each an interface with one implementation first): `ViewStore` (where views persist), `ScratchLayer` (the overlay), `SessionPolicy` (quotas, expiry, capabilities; data),
  `PresenceProvider` (peers; `PresenceTable`), `ConflictView` (how overlapping patches render; none at first), `Compactor` (how `compacted` merges; by block at first).

Requirements this adds (to be numbered with R-PIN-1..9 when promoted into REQUIREMENTS.md): a session is the only holder of views; one session cannot read another's pending edits; a resumed
session has the same views and positions it had; quotas refuse with a structured error naming the limit; presence never reaches the durable log.


## 8. As built (2026-11-24)

Files: `lib/include/sub0canvas/view.hpp` and `session.hpp`, `lib/src/view.cpp` and `session.cpp`, `lib/tests/test_views_sessions.cpp`, `bench/bench_session.cpp`; requirements R-PIN-1..13 in
[REQUIREMENTS.md](REQUIREMENTS.md). Built on public APIs only (`Canvas`, `applyReply`, `Store`, `InboxReader`, the resolver); nothing in the block index was touched.

* **Records are events.** `view.put@1` and `session.put@1` carry the whole record (an upsert, last in merge order wins); `registerViewReducers` folds them into `ViewsState` and adds the
  subscription reducers if the registry has none. `LogViewStore` is the one `ViewStore`. Pending edits and presence are the session's memory, never the log's, so a resumed session has its
  views and positions but not its pending edits.
* **One subscription per view** (`view:<id>`, owner = the session id): its cursor is the view's store position, the inbox is the store half of a delta, and `Session::subscribe` adds free ones. Both count
  against the session's `subscriptions` quota. Events of the view, session and subscription kinds are dropped from deltas (`isViewBookkeeping`).
* **Pin** is `{texts: path to {id, revision}}`, and `Position.seen` is the cut of the store's events: a frontier, so another writer's event that arrives
  late stays outside a pinned view. An unpinned view keeps the texts its last refresh left it at, so its first refresh after `unpin` is the delta since
  the old pin. `Position.generation` is the sum of the canvas's file revisions, for people to read: nothing decides by it.
* **The canvas is events** (`canvas_events.hpp`). An accepted edit is recorded as `canvas.edit@1`: the content ids of the text edited and the text made,
  the line operations (none when only the whole new text reproduces the bytes) and who. The command that asked is recorded beside it, as its receipt
  ([AUTHORING.md](AUTHORING.md) section 3). `recordEdit` keeps the texts a
  replay can need in a `BodyStore`; `replayEdits` rebuilds the canvas and its history, restarting from an edit's own base where the file was changed
  outside the canvas. The host replays first and loads the current texts after.
* **Editing** is `stage` then `land`. `stage` applies a reply to the view's `ScratchLayer` (`FileScratch`: pending text per file, in the view's own numbering) and tells at once where it meets
  others' changes (`overlaps`, advisory). `land` turns the pending text into hunks against the pinned text (`diffLines`) and applies them through `applyReply` with `baseRevision` set to the
  pin (grouped by base revision), so the canvas rebases or refuses; a refusal names the other actor and revision, found by `conflictSince`, which restates the canvas's own rule (a test holds the
  two together). `partial` is the default, `atomic` applies nothing at the first refusal. Refused hunks stay pending after `land` and move to `kept` after `advance`.
* **Four forms** (`view-delta-1`): `brief` (counts, top-3 kinds and actors, overlaps; 355 bytes at 20 or 1,020 edits), `elided` (new text, changed lines marked `+`, `... (n lines)`), `compacted`
  (net hunks per block through the `Compactor`; `compact.by` = `block` or `block+item`), `full` (every edit's hunks and every event). Each carries the brief. Over budget a form degrades whole to the next
  (full, elided, compacted, brief) and says `requested` and `degraded`; there is no paging inside a form yet.
* **Containment.** A session id is checked against the caller's identity on every `attach`; another session's view id answers `unknown-view`. `SessionPolicy` is an interface (`DataSessionPolicy`: limits per actor,
  required capabilities, touch granularity as JSON); expiry compares numbers (`idleTtl`, `sweep(now)`, `attach(.., now)`).
* **Costs and limits to know.** `currentPosition` and `makeDelta` scan the canvas's paths, so a whole-canvas scope should be narrowed by path prefixes at scale; `Canvas::textAt`
  returns copies; an atomic `land` over several base revisions copies the canvas (so does `applyReply`'s all-or-nothing); the caller keeps its `BlockIndex` fed, and `advance` resolves held anchors against
  the index as it stands (the session's own landed lines are not yet in it). The channel (R-PIN-8) and peer patches (no requirement row yet) are not built; `openChannel` refuses a pinned view naming the pin.
* **Limits left.** Need design: the canvas-path scan in `currentPosition` and `makeDelta` (a per-scope change index), `Canvas::textAt` copies, the canvas copy on atomic land (a canvas undo), the workspace feeding the `BlockIndex`, paging inside a form, the channel (R-PIN-8, with Fabric W4), peer patches (R-PIN-13).

## 9. Saved definitions, composition, and catalog review

A **view definition** is reusable intent. It names source through logical mounts and contains a selection expression with fold detail.
A **definition revision** is immutable. A **catalog head** is the published revision of a stable view or model ID.
A **session** applies named definitions and local overrides against source pins. A **bookmark** records the exact revisions and effective overrides
needed to reproduce that selection. Session cursors, scratch edits, and authority to write belong to the actor's session. A shared bookmark grants
no access to source, catalog records, or edit addresses.

### Local contract

The Folding Lab implements this contract against its pinned worked project. `canvas-view-1` documents carry `id`, `revision`, `parent`,
`kind` (`view` or `model`), `name`, `tags`, and `expression`. A model names a registered type and content, currently `geometry-index`.
The revision is the content id of the canonical JSON of these application fields (keys sorted, tags sorted and unique). A reference is `{"op":"ref","id":"…","revision":"…"}`.
`canvas-bookmark-1` binds the sample source fingerprint, imports, accepted model revisions, and local overrides.
Export definitions with their dependency revisions and install those definitions before restoring a bookmark on another catalog.
The file format carries logical mounts and pinned digests. Providers resolve their own mounts and enforce access.

Selectors include explicit empty, file, component-aware folder, revision-bound numeric range, and a named block at a pinned source.
Booleans operate on canonical intervals. Union keeps greater detail, intersection keeps lesser detail, and difference keeps the left detail outside
the right coverage. Complement names a finite universe. The unfolded domain includes only requested full coverage and is independent of the
renderer and its budget. A request with a range from another source revision returns an unresolved error.
The core resolves exact symbols at a supplied pin. Mapping targets between historical revisions belongs to the shared anchor resolver integration.

**Additive imports and ordered stacks have different rules.** A session imports its definitions with union by default. If a geometry view opens `math.cpp`
and summarizes `collision.cpp`, and a physics view does the reverse, their union opens both. A `stack` applies `layers` from bottom to top;
each layer has an `expression` and may have an `exclude` expression. Within a layer exclusion applies first, then the layer's expression wins
on the spans it selects. In an ordered stack, the physics view can therefore collapse the math spans it summarizes. Removing that layer restores
the detail underneath it. Layers can themselves reference composite views. The native sweep resolves ordered directives in one pass over sorted boundaries.
A session's final local patch can override detail or exclude coverage. It is distinct from the source refresh delta in section 3.

### Appending a saved selection across files

The Folding Lab proves this on its pinned sample mount. **Append** adds another selection to the receiving view. It keeps the receiver's current
selection and presents newly introduced files after the existing files in the flat document. The tree can still use workspace order.
Default composition is additive union. An ordered override remains an explicit stack operation.

| Operation | What the receiving view stores | What happens on publication |
|---|---|---|
| **Append reference** | Stable definition ID, accepted revision, source pins, and the update policy | Keep the accepted revision by default. A review or follow policy can advance it. |
| **Append copy** | A local snapshot of the authorized, evaluated selection at its source pins, with requested detail and optional origin metadata | The copy stays at its own pins. Changes to the origin's definition or dependencies do not change it. |

A copy captures the selection before the renderer lowers detail to fit the budget. Both forms carry source selections. Source bytes, scratch edits, write authority, and copied access rights stay outside the bookmark. Opening, sharing, or re-pinning either form checks
authorization at the referenced mounts. A copied selection carries its evaluated spans and has no live dependency on its origin or
transitive model definitions. The origin ID and revision can still be shown as provenance.

On overlap, coalesce spans by mount, file, and source revision. Keep one presentation entry for the file and take the greater requested
detail on overlapping spans. When the same mounted file is already present at a different revision, surface the conflict and keep the
receiving view unchanged until the user chooses a pin or an explicit comparison. The receiving workspace fits one budget across both
selections, with its recent explicit unfolds taking priority. Budget reductions leave the stored selection and bookmark reproducible.

For example, a gameplay session can append the tagged **Maths & Geometry** selection to show geometry headers alongside its current
source. A reference can preview updated geometry coverage when the team publishes it. A copy keeps the original pinned selection while
the developer makes local changes to which blocks it shows. Tags find definitions. Sessions store the selected IDs and revisions so a
newly tagged view cannot silently enter an existing composition.

The lab's `append` operation takes `as: "reference"` or `as: "copy"`. `project-workspace` builds one ordered batch for the
CLI or SDK, then applies the native workspace budget after clipping each file to authorized spans. Interactive fold actions are retained
per file during the lab session. Bookmarks capture the composed selection and source pins. F8 still owns the product tree, multi-mount
authorization, and resolving conflicting or historical pins through the shared anchor resolver.

### Publication and delivery

**The catalog** is `view_catalog.hpp`, served by `sub0canvas serve --views DIR` as `saved-view-1` over the shared envelope: `DIR` is a bare git repository of
its own, made at the first publication. One `view.catalog@1` event is both the commit and the notification of a publication. The event's writer owns what it
publishes. A publication for everyone is in the repository's shared refs; one with named readers is in the never-pushed ones, and a publication carries only
definitions that are new, so it never copies one that is restricted.

* Readers belong to the id: who may read it now reads all its revisions.
* Ids are one namespace, so publishing under a taken id is refused and says no more than that.
* A replica never receives the restricted publications, and follows the owner's next public one over them. It does not follow a withdrawal it never saw.
* The log may come from another clone: a publication changes only its writer's ids, and installs definitions only under ids that have no head.

| `op` | takes | answers |
| --- | --- | --- |
| `list` | `tag`, `name` (both optional) | `entries`: the readable heads |
| `get` | `resource`, optionally `revision` | `document` |
| `publish` | `resource`, `expected` (the head seen, or null), `document` or `withdraw: true`, optionally `dependencies`, `readers`, `preserveParent`, `seed` | `document` (null after a withdrawal) |
| `heads` | `ids`, optionally `known` | `heads` |
| `closure` | `expressions`, optionally `bindings`, `additions` | `references`: what each stands for to this actor; `definitions` |
| `changes` | `ids`, `since` (a `frontier-1` text), optionally `known` | `entries`, `coalesced` |

Every answer has `at.frontier`, the cursor for a later `changes`; it covers only the publications that were the actor's to know of. Refusals: `bad-request`, `not-found` (also: not yours to read), `stale-head`, `too-large`,
`bad-cursor`. The actor is the server's `--as`. A server started `--vouched yes` instead takes each request's `actor`: only for a caller that authenticates
its own clients, as the lab's server does; a bridge that passes a browser's bytes through never starts one.

**The lab** serves its sessions at `POST /fold-lab/views` over a vouched server. Open returns an actor credential, session token, feed key, and initial
authorized heads plus cursor. The actor credential may be kept across provider restarts. Subsequent commands use the session bearer token. A session's
cursor is a name for such a frontier. The catalog is kept outside the checkout; supply a dedicated directory with
`SUB0CANVAS_VIEW_CATALOG` to isolate a lab or integration test.

`attach` and `watch` establish explicit and transitive subscriptions. Read changes through `changes` or the SSE feed at
`/fold-lab/views/events`, independently of source pins. The feed coalesces intermediate publications by resource under backlog and signals
when it does so; it is woken by publications made through the same lab server. A cursor the session does not hold returns `gone`; `heads` obtains a new one.
`ack` advances the delivered cursor independently of accepted revisions. Pull and SSE can include a small definition delta. The exact revision pair can also be requested through `definition-delta`. Access is checked again when resolving a reference, applying a catalog change, or serving the source projection.

**Review by default.** `preview` describes definition changes (including changed geometry-index keys) and effective coverage changes
with local overrides applied at the same source pin. The review fingerprint binds the session generation, the candidate, and the resolved dependencies.
`accept` takes this fingerprint and refuses a stale review. `policy` enables automatic follow per attached definition or model. `refresh`
applies compatible changes together and retains the last accepted selection when it cannot apply a candidate. `bookmark` captures unchanged
bindings even when the catalog advances. `restore` verifies the source fingerprint and authorization again.

### Boundaries and next consumers

The loopback provider proves a local catalog, expiring sessions, and authenticated per-session review and delivery. Hosted catalog discovery and federation
belong to W7 and the Fabric W4 transport. The lab uses one pinned sample mount. F8 will supply the shared workspace projection, and the source-addressing
work will supply historical range rebinding and the separate actor checkpoint. Full collaboration source-event delivery remains tracked in section 4.
