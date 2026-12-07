# Follow-up session: the Canvas viewer as the front door, the backbone of the portal view

**Part of the next milestone, the Canvas backbone** (owner, 2026-12-01: "the next milestone is the Canvas backbone which includes the Canvas Viewer as the
backbone of the portal view"). The squad's side of the whole milestone is its [backbone plan](https://github.com/CraigHutchinson/Sub0Squad/blob/main/docs/sessions/canvas-backbone-adoption.md).

Backlog: item 1. Design (why, and the whole plan across repositories): Sub0Squad's
[canvas-front-door.md](https://github.com/CraigHutchinson/Sub0Squad/blob/main/docs/sessions/canvas-front-door.md). **This brief holds Sub0Canvas's work items
and their status**; if the two lists differ, this one is current. Planned 2026-12-01.

## Goal

The viewer becomes the front door to a workflow: a **shell** that a consumer extends with **data** (pages, panels, view specs, commands, live feeds) and serves
through a **provider**. A reader can follow a chosen worker, see layers drawn by view specs (the task graph among them), and see which links between layers are
stale or broken. Forward only: no loader or fallback for formats from before this. The core stays free of I/O, and the shell names no consumer.

Standing of the plan: it is the viewer part of the next milestone. All eight of the design's owner decisions are answered (2026-12-02; the design, section 11), and F1 may start.
Those that shape the items here: the viewer may control runs on loopback (F2, F4), with a new-project panel where the prompt is iterated with a scoping agent session worker
(not yet an item); the consumer's old portal is replaced in F1, so its run, home, evidence and engine views are missing until F2; a person's live position is published by
default, on this machine only, never logged (F5); the first-party squad extension may run script in the shell for development convenience (isolation for third-party and user
script is later, backlog item 21; FD5 stays data only); where a person looked is not recorded. The rest of the owner's order for other work is not changed by this brief.

## Left

Sizes: small (Haiku-class), medium (Sonnet-class). Each item is a change of its own, with its test seen failing first. Phases are the design's.

| # | Work item | Size | Test seen failing first | Phase | Status |
|---|---|---|---|---|---|
| FD1a | **Mountable shell:** a composable entry page, a router over the URL, panes mounted into a host instead of one global state on fixed ids | medium | a host page mounts the shell without `fixtures/demo.js` | F1 | built |
| FD1b | **Keyed patching** of the code and inspector panes | medium | an update leaves scroll, folds and typed text where they were | F1 | built |
| FD2 | **Provider seam:** a static provider for opened folders and replay files and an HTTP one: manifest, documents, changes after a frontier, a typed state read, commands, connection state. **Live feeds, and a growing text among them** (a model reply still being written, thinking and answer apart; the design, section 4.4): appends from an offset, a cut said and never a silent gap, the end handing over to the durable record by the same key, readable before any document exists; and one generic **text stream** renderer for it. A snapshot sequence that is not `turn-N` alone (a turn is one model call, and a producer rewrites its snapshot within it) | medium | a fixture provider appends a snapshot and an event after load and the page shows them without reload; text appended to a feed appears as it arrives, with no document loaded, and a reader that reconnects gets what it missed | F1 | Snapshot and growing-text readers built against fixtures. Native archived and live event delivery built. Native archive and live providers can deliver source snapshots. Native text pages are built. The native saved transcript handoff is built. Offline source-and-activity replay is built. Indexed publications retain earlier same-turn source in live cuts, archives and replay. Offline replay opens authorized saved transcripts from archived bodies |
| FD3 | **`activity.touch@1`** (the design, section 4.2): writer and reader with conformance vectors, the projection of touches per subject (C++), the selector over targets | medium | the vectors round-trip; a two-lane fixture gives each lane its own newest focus | F1 | Native codec, selector and bounded query built. Both loopback providers expose activity state |
| FD4 | **Follow** (4.3): following, held, pinned, free; active now; dwell policy as data; the URL form with a frontier | medium | following lane A, an event of lane B moves nothing; a click holds and counts; a late event changes nothing under a pin | F1 | Active now, follow, hold, session pins and archive pin reopening built. Durable live pins and frontier replay remain open |
| FD5 | **Extension registry:** `extension-1` as data, pages and panels composed of shell renderers, a fixture extension, a check that the shell code (`src/`, `index.html`) names no consumer. **Starts by settling the contract's home** with Fabric W7 and the panel contract in [MODULES.md](../MODULES.md) | medium | the fixture's page and panel appear with it and are absent without it | F1 | [Implemented in Canvas](../EXTENSIONS.md). The provisional W7 contract home follows the recorded Canvas-first default |
| E7 | `events` over the store resumes by frontier (backlog item 20, Fabric's adoption plan A6; A5 is built) | as there | a late event is neither repeated nor skipped across completed reads | F1 | Archive and live scoped event providers consume the native store query |
| FD12 | **Hidden tags apply to `events`** and to anything the changes operation serves | small | a private item's put appears in no reply to a reader whose policy hides it | F1 | Native archive and live events enforce policy. Scoped layer cuts replace or withdraw layers, including in pinned live views. Activity and source retention rules are tracked separately |
| FD6 | **Commands:** schema and class, the shell's forms and confirmations, request ids, the shared envelope, structured refusals | medium | a `spend` command cannot be sent without the shell's confirmation | F2 (answering), F4 | open |
| FD7 | **Layers in full:** state, tags, links and data on layer items in the one projection (snapshot and `query-1`), a backlinks operation, any layer drawn from its `layerMeta` | medium | a bundle with a `deficiencies` layer shows state and links | F2 | built for snapshots, queries and scoped live, archive and offline reads. Cross-document assignment is FD11, and windowing is V1a |
| FD8a | **`view-spec-1`**, the renderer registry, `list@1` and a table, budgets | medium | one fixture draws by spec; an unknown renderer falls back and says so | F2 | built in Canvas with the provisional W7 contract home, shared bounded projection and list/table fixture |
| FD8b | **`graph@1`** (the compound layered layout, placed from structure alone), badges and live marks | medium | one orchestration fixture draws as a list and as a graph; a status change moves no node | F3 | built in Canvas with bounded compound layout, badges and authorized live marks |
| FD9 | **Link health** (6.3): `item.link@2` with `seen` (a content id over the target fields the kind's policy names), restatement, `putLinks`, `link-policy-1`, the health derived in C++, the report | medium | a change of a named field reads stale; a change of `data` or state leaves it ok; a target outside scope reads elsewhere, not missing; replay equals live | F3 | native receipts, typed policy and audit built; query and viewer show derived health. Scoped providers use the default policy |
| FD11 | **A store item's anchor can name its document and carry a source anchor** | medium | an item anchored in one document resolves, or reads orphaned, in another; never to a block that only shares the id | F3 | Built for single-document live, archived and offline cuts, with read-only viewer navigation. Multiple receiving documents need an explicit binding. |
| FD10 | **People:** a writer and actor filter in `SubscriptionQuery` (or [VIEWS.md](../VIEWS.md) corrected), the first `PresenceProvider`, `presence@1` with its time to live; claims stay a source of presence | medium | an inbox selects one actor's events; presence expires and never reaches the log | F5 | open |
| FD13 | **Deep links for sharing context** ([MOCK_SQUAD.md](../MOCK_SQUAD.md) 7 item 6): a documented, stable link to a document, turn, block, layer item or frontier that any tool, message or document can carry, and that says what it cannot resolve. Builds on FD1a's router and FD4's URL form | small | a link made outside the viewer opens the named block and item; one whose target is gone says so and opens nothing else in its place | no phase gate; provisionally after F1 | Built for exact document targets and verified archive frontier pins. Durable live pins remain in FD4. |

The [scoped layer cut](../QUERY.md#scoped-document-layers) identifies the authorized layers independently of the immutable source publication.
The native viewer fixture changes an item without publishing new source, then revokes it while pinned. Archive and offline replay use the same scoped
projection.

[Shareable context links](../QUERY.md#shareable-viewer-context-links) name the document and verify the requested turn, block and item before
displaying the view. A verified archive pin also identifies its event frontier.

### Review follow-up, 2026-12-06

An imported snapshot with two items in the same layer and with the same ID must fail exact item-link resolution. Prove that a link to
`review%23finding` reports ambiguity and leaves the item view closed when `review` contains two `finding` entries. A unique match in the
named layer should still resolve when a different layer uses the same ID.

**How this sits with other items.** FD1a and FD1b are page work of V1a (backlog item 7), pulled forward; the rest of V1a's windowing is needed by phase F5, or
sooner if the K0 budgets on a followed document say so. FD2's HTTP provider shares its transport with Fabric W4. Live following needs E7.

The static shell accepts `S0CanvasViewer.mount(host, options)`. The host supplies the `data-canvas-part` slots shown in
`index.html`. Each instance owns its pane state and accepts folder or bundle entries through `load(entries)`. The optional route reads and
replaces the hash and subscribes to changes. The standalone page supplies the URL adapter, while embedded hosts can omit it. Call `destroy()`
to remove the instance's handlers and release its panes. The shell tests mount independent hosts and switch turns in the demo while checking retained
code rows, inspector history, folder folds, scroll, and the focused search input. F5 owns windowed lists.

The shell's provider option reads a manifest, exact snapshots, and completed changes. It exposes connection state and retries with the last
committed Fabric frontier. A document version is independent of its turn number. The reader applies event pages only after the final frontier
and every required snapshot have arrived. A gone page is retried from the same frontier. A gone frontier can be recovered from a new
snapshot manifest that supplies a consistent frontier. Opening a local folder or bundle and destroying the viewer stop the live reader.

The loopback test exercises the [shared request envelope](https://github.com/CraigHutchinson/Sub0Fabric/blob/main/docs/CONTRACTS.md#7-the-request-envelope)
with a fixture schema. The host supplies the endpoint and schema. The reader treats the serialized `frontier-1` as opaque and preserves
large Lamport values byte for byte. The fixture's wire fields are provisional until the production endpoint and Fabric W4 transport are wired.
The endpoint must supply the complete set of visible document versions when it changes and return E7/FD12's policy-filtered store cuts.
The loopback provider sends native QueryServer event pages from a verified archive or a completed cut of a managed directory root.
Browser requests cannot override the store's hidden-tag policy. A cut that changes while paging makes the reader retry from its original
frontier. The event panel replaces its previous batch when the new cut arrives. Scoped layers reconcile with each completed cut. Source publications retain their independent identity. See the [native receiving path](../QUERY.md#live-scoped-event-provider) for setup and the reader boundary.

The growing-text fixture adds complete visible feed declarations to the manifest and completed changes. Each `text@1` feed has a stable key
and a label. The reader asks for the next UTF-8 byte offset of each channel independently and appends only complete replies for the requested key.
A provider that has shed earlier bytes supplies an explicit cut and the offset of the first retained byte. The panel marks the omitted range,
keeps the reader's held scroll, and offers the durable item when its matching document, layer, and key arrive. A completed stream can stop polling
before that item arrives. Revoking a declaration or refusing access discards that live text. An offline interval keeps the reader's last
confirmed offsets and reports that the feed is unavailable. The local native provider reads
[append-only text channels](../QUERY.md#live-text-channels) and applies the store's hidden-tag rules. The [saved transcript handoff](../QUERY.md#saved-transcripts) resolves an authorized control
item to its captured text in both live and archived stores. Offline export includes visible saved transcripts from the same archive. A capture writer into this binding remains open.

**Follow and hold.** The viewer reads the native activity projection and uses its opaque touch identities. Clicking a lane selects its exact writer
and section. An activity receipt names an exact provider document version and can follow a retained revision past the tip. Latest uses the empty selector and a configurable dwell. Navigating or scrolling holds the selection. Resume applies the newest
matching focus when its recorded target is available. Focus links carry `follow` as an encoded selector and optionally `held=1`. Held links and archive pins carry the exact source receipt when one was recorded.

A session pin freezes the displayed document snapshot, event batch and streams. Check changes reports visible events received while pinned.
Unpin returns to the tip. Live session pins stay in this browser instance. A source-bearing verified archive can issue a shareable pin that reopens the exact publication and
frontier. Reopening a pin against another publication reports it unavailable. The [offline replay export](../QUERY.md#offline-archive-replay) provides per-lane touch, turn and play controls
from an opened folder. Durable live pins remain open.

**F1a acceptance fixture.** The [two-lane scenario](../../fixtures/front-door/scenario.json) is driven by
[`test/view-shell.test.js`](../../test/view-shell.test.js) through the native provider. It starts with a waiting stream, publishes exact same-turn
source versions while the viewer is open, delivers a late event from another lane, and exercises follow, hold, resume, pin and return to the tip.
It opens the saved transcript, reopens an archive pin, and replays that same archive through the plain offline shell without the fixture extension.
The fixture checks that the private item stays out of delivery and replay. The consumer's half is in the design, section 9.

## Done means

For F1a: each F1 row's test passes after being seen failing; the fixture shows follow, hold, pin and return to latest; an opened folder replays it with no
server; without the extension the folder opens in the plain viewer; the shell-code name check is in the suite. For the viewer part of the milestone: the design's phases F1 to F5.
On close of each phase, move what holds into the design documents here and shorten this brief.

## Environment and constraints

[AGENTS.md](../../AGENTS.md) ("Rules"). In particular: no dependencies and no build in the viewer; the library core does no I/O; one implementation of the
store's rules, in C++; one current account of each format; the repository is public.
