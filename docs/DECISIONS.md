# Decisions

Status: the record of what is decided and why (entries to 2026-12-12). Issue #5's Node-bridge check names section 7; that decision is in section 5 ("Native HTTP is the local default"), and section 7 is the Sub0 libraries. Each row is a decision, its one-line reason, and the seam that keeps it revisable; options and their pros and cons appear only where an arm is still open (section 9). A decision
changes by a new row here with its date, never by an edit that hides the old one. The reasoning that produced them is in git history (tags v0.3.0 and v0.4.0 hold the documents as they were); the design each decision serves is in
[BACKBONE.md](BACKBONE.md) (amendments A1-A22 in section 14.2, the register of open arms in 14.3), [SCALE.md](SCALE.md), [VIEWS.md](VIEWS.md) and [CHANGE_VIEWS.md](CHANGE_VIEWS.md).

**The yardstick** (owner, 2026-11-23, also in AGENTS.md): every decision is judged on three axes together: **data-driven** (behaviour in policies and formats a client may supply, not hard-coded), **extensible** (a seam with more than one
implementation proved, even if the extra ones are proofs of concept run only as build or release gates) and **performance at the core** (scale is a design input; the budgets of SCALE.md apply to every new module). Beside them: one truth
(one implementation of each rule, one home for each fact), offline and local first (nothing leaves the machine unless a person sends it), reproducible (the same inputs give the same outputs on any machine), reuse before invention.

## 1. Release and format

| decision | reason | seam that keeps it revisable |
|---|---|---|
| v0.3.0 (moved proving grounds) and v0.4.0 (B0 format, store, inbox, claims, history, resolver, query layer, views and sessions, mock squad to MS5) are tagged; the next tag is breaking for Sub0Squad ([INTEGRATION.md](INTEGRATION.md)) | unreleased work and Sub0Squad's copies piled up; a tag runs the full tier | the tag is the release check; the pin is Sub0Squad's PR |
| Versions are whole-product (owner, 2026-12-12): one number for the library, the command line, the viewer, the MCP server and the Antigravity plugin; 0.5.1 to 0.6.2 are product milestones, currently untagged. The VS Code extension alpha keeps its own version until it is published | two version stories (the MCP server at 0.6.x against 0.5.0 everywhere else) left a reader unable to say what a version was a release of | release checks and a tag turn a milestone into a published release; the pin is Sub0Squad's PR |
| One format revision: per-turn `events` with `eventsFrom`, revision ids as opaque strings, texts by content id, item `id`, anchor column and range, `layerMeta`, `policies` (O5, A1, A3, A13) | the viewer, Sub0Squad and the live server need one shape; per-turn events keep a bundle at 2.5 times one turn, not eight | one shape of `layered-doc-1`, read strictly where it matters and open to new fields; a field that changes meaning gets a new schema name |
| The C++ standard is C++23 (O8) | the family is C++23; `std::expected` and `std::print` are used; lowering it buys reuse no consumer needs | the toolchain floor in [TESTING.md](TESTING.md) |
| `std::expected` replaces `std::optional` only where the caller loses a reason, one public function per change, each tagged for [INTEGRATION.md](INTEGRATION.md) | a signature change is breaking; `applyEdits` was the first | the owner picks the next function |
| Fixture regeneration (ids, `index.outliners`, a format change) is one deliberate batch per change: a hand-reviewed diff of every changed line, a mechanical "identical modulo what changed" check, the changed deterministic metrics accepted through the metrics tooling with a reason, nothing regenerated silently | the attempt replay and the mock attempts' hand-written expectations are the check on the library; a regenerated fixture proves only the writer | the check script is one-off and not committed |

## 2. Where the data lives (O2, O3)

The data is not one thing; each kind has its own home:

| kind of data | home | reason |
|---|---|---|
| the document | the working tree and its git history (`DocumentSource` "local/worktree", the git adapter) | already in git |
| shared annotations (comments, threads, states, claims) | events in git under `refs/sub0canvas/<document>/<writer>`, one append-only ref per writer, merged by Lamport clock with the writer as tie-break; **private items go to `refs/sub0canvas-local/...`, never pushed** | the Gerrit NoteDb, git-bug and Radicle pattern: offline, replicated, content-addressed, no noise in branches or diffs, no write conflicts. Pushing to a public remote makes annotations public, so nothing is pushed until the owner asks |
| derived caches | per user, keyed by object id, shared by every clone and worktree of a repository (A19); only what differs stays under the git common directory | a work-dominated monorepo is several clones of hundreds of gigabytes; deleting a cache costs time, never data |
| per-reader state (inbox cursors, folds, the server token) | the user's state directory (`dirs.state("sub0canvas")`), keyed by repository | private and small |
| exports | on demand, scoped by a query (A11): `sub0canvas export review --query ...`; a view, never the truth | deliberate |
| configuration | committed under `.sub0canvas/` (identity policy, command allowlist, policy files) like `.editorconfig` | part of the project, reviewed like code; annotations never go there |

Consequences adopted: one writer per **segment** (per ref), the store reads many; every event carries its writer and a Lamport clock (A15); the log is never rewritten per writer; the log is a module of its own (A18); the `Log` interface gains a
`GitRefLog` in the tool, not the core. **The seam is proved by more than one backend** (owner amendment 2026-11-23): the directory store (committed files and local-only are one implementation with two roots) and git refs are real; **git notes (C) and SQLite (E)
are proofs of concept**, each just enough to pass the one store contract suite (append, `since(cursor)`, atomic batch), run only as optional build and release gates, off by default, linked by no consumer, promoted to a real backend only if one proves good on
the budgets of section 5.

## 3. Identity and writers

| decision | reason | seam |
|---|---|---|
| Block ids are **deterministic birth ids** (O4, A16): a hash of the revision a block first appeared in, its path and signature there, and an ordinal among identical births, carried thereafter by the usual rules | no counter and no coordination, shard-safe, and replays given the same birth revisions derive the same id, so an annotation synced through git can resolve on another device ([block identity](clean/block-identity/spec.md) S3, S50 say when); a body edit, or a rename that keeps half the body, does not change it (content-addressed ids would orphan every layer on each edit; random ids differ per clone) | tests never spell an id (R-ID-11) |
| A record's writer is a composite `{namespace, writer}` (project, source home, source-local id) (D6) | two homes both mint `w-000001`; browser-facing keys are opaque | the envelope |
| The event envelope is frozen with no `seq` and no `type` (A22) | Sub0Squad's `journal-1` line is `{seq, ts, type, d}` and Canvas's is `{kind, writer, lamport, subject, time, payload}`: no shared field name, so a reader tells them apart by shape and a merged stream never carries two meanings of `seq` | `EventSource::since(position)` carries the position |
| Ordering is data (D4): the order rule is a header field of the stream (`seq`, `lamport` with writer tie-break, `aligned-time`), one streaming merge for all | three projects order three ways | the stream header |
| Spikes are marked by the topic policy; `lineage@1` only reads the mark (O13) | one owner for the definition | `lineage@1` |
| Scale profile B and change views are requirements (O12): R-SCALE-5 to 9, A19-A21, U12, R-CHG | measured on a private monorepo, numbers only | SCALE.md, CHANGE_VIEWS.md |

## 4. Sources and the network

* **GitHub (O7)**: read-only through the user's `gh`, in a separate target that Sub0Squad never links, so "nothing leaves the machine" holds there; tests read captured files only (R-SRC-8); write-back only through `WriteSink` behind a person's confirmation. git-bug's
  bridges are the prior art for mirroring GitHub items into the git refs of section 2 so they can be read offline. Seam: `ItemSource`, `WriteSink`.
* **Tree-sitter (O9)**: superseded by section 12: it is the one outliner for every language. Grammar downloads that serve the project are approved where the grammar's own licence permits ([AGENTS.md](../AGENTS.md)). Seam: `OutlineProvider`.
* **The store in Sub0Squad (O10, D5)**: physical per writer (a segment per attempt, in the per-project format, behind an option off by default), logical per project by a read-time merge across homes, never a move of data; Sub0Squad's work registry is the merge's source list.

## 5. Transport, portal and Sub0Fabric

| decision | reason | seam |
|---|---|---|
| **Protocol first** (D7, O6): one versioned query and event protocol (`query-1`, [QUERY.md](QUERY.md)) with golden contract tests, independent of transport; the transport only calls `QueryServer::handle` | the server question was mis-framed as Node against C++ | the transport seam |
| **Native HTTP is the local default** (owner 2026-11-23); HTTP/1.1 the required baseline, HTTP/2 the target where tooling supports it; **stdio JSON lines** the second transport; the Node bridge an optional delivery process, not the default | Platform's `net` has landed (`SocketListener`, `SocketStream`) and Sub0Squad's portal already serves HTTP on it; the viewer avoids the six-connection limit with one cursor-addressed event stream per page, so HTTP/2 is an optimisation, not a prerequisite | one `IHttpFront` / `IHttpClient` seam in Fabric `transport` |
| HTTP implementation A first: Sub0Squad's hand-rolled HTTP/1.1 server and client lifted onto Platform `net` (loopback, per-run token, `Origin` and `Host` checks against DNS rebinding, path-escape check, response caps) plus server-sent events, no TLS; implementation B is Boost.Beast (already built in Sub0LlmEngine behind the same interfaces), adopted if hostile-input exposure or HTTP/2 matters; one contract suite both pass (agreed with the owner 2026-11-24) | three hand-rolled HTTP surfaces collapse into one `http` module (D10), homed in Fabric `transport`; Platform stays mechanism-only | the seam; [Sub0LlmEngine issue 1](https://github.com/CraigHutchinson/Sub0LlmEngine/issues/1) tracks its adoption |
| Projections are policy (D11): the remote viewer's field allowlist, opt-in project list and opaque ids are **one** projection definition read by the native portal and any Node viewer; `layeredJson` and the query layer share one writer | no second hand-written projection | `projection.hpp` |
| Portal integration (D8): within at the data layer, integrated at the shell, beside as step one, in that order of delivery: deep links from a portal row to its canvas view, then an integrated shell, then work items, campaigns and executions as Canvas items with links through Fabric's merged reader | Sub0Squad's portal must extend the canvas views, not become a second app; the viewer's `centre` is already any layer key | view definitions are data |
| **D8 re-ordered** (owner, 2026-12-01): the shell is the front door, looking forward only, and part of the next milestone: the Canvas backbone, which includes the viewer as the backbone of the portal view; **deep links are kept open and reprioritised, not dropped** ("keep this open as deep links for sharing context is of value for other work, so its not dropped, just reprioritised") | the squad is views, pages and controls inside the viewer, not a portal beside it; a link that shares context is useful to other work with or without a portal. The row above keeps the rest of D8 ([brief](sessions/canvas-front-door.md): FD13) | view definitions are data |
| **Sub0Fabric is built now** (O11, owner 2026-11-23, D1-D3), as its own repository: F0 lifts Sub0Squad's journal (segment, torn-tail recovery, `journal-1` codec, tests), behaviour-preserving; Canvas's events are the second user; modules `segment`, `record`, `order`, `cursor`, `store`, `transport`, `projection`; no dependency on Canvas, Squad or Log. The Canvas core never links Fabric; `app/` wires a Fabric store to the core's `Log`; Fabric proves the Canvas envelope as a second record shape in its own tests | the extraction trigger (a second consumer of the same mechanics) was already met by `journal-1`, the designed event log and Sub0Log's segment merge; the risk (designing for consumers that have not used it) is met by lifting what already runs | `Log` / `EventSource` in `event.hpp` |
| Sub0Log is not extended: its contract is lossy by design (it counts drops; a domain log must never drop). It gets a **read-only codec adapter** in Fabric, so the portal shows diagnostics beside work; Log itself is unchanged | a second proved codec for the record seam | the codec seam |
| **One envelope, one binary, one process** (2026-12-07, Opus-reviewed): the pinned Git source answers `query-1` ([QUERY.md](QUERY.md#10-the-git-backed-source)) and `sub0canvas serve` routes by `schema`, one process for every client ([the server](QUERY.md#the-server-and-its-sessions)). `canvas-event-provider-1` and `saved-view-1` keep their schema names over the same envelope; `saved-view-1` is the catalog's protocol ([VIEWS.md](VIEWS.md) section 9) | browse and `query-1` ask the same questions; the others ask different ones (a store cut, and writes), which one router tells apart. A process per schema and per pinned commit gave nothing but lifetimes to manage | the envelope's `schema` member |
| One native worker, `sub0canvas serve`, speaking JSON lines over stdio, owns a document; `tools/serve.mjs` is a bridge that holds the token, `Host` and `Origin` checks and forwards (2026-12-07). HTTP is the bridge until Fabric W4's front replaces it | the viewer, the CLI and an editor need one writer and one set of rules, and that does not wait for a transport | the contract is the envelope, not the transport |
| The saved-view catalog is `view.catalog@1` events in the C++ store, in a repository of its own (2026-12-07, [VIEWS.md](VIEWS.md) section 9). The lab keeps only its sessions and review, and vouches its actors to a server of its own | publications are events already; validation, readers, references and cursors have one implementation | `--views DIR` |

**Fabric's budgets** (binding on every module, each a benchmark from F0): append O(1), one writer per segment, no lock, durability a policy (per record, per batch, per interval; default batch); `since(cursor)` O(records returned) through a sparse offset index, never a
rescan; merge streaming k-way with memory bounded in the number of segments; parse with simdjson on-demand and zero-copy views; the git-ref backend writes one commit per batch, never per event; live fan-out through one in-memory ring shared by every subscriber;
projection computed once per refresh and shared across clients; indexes and caches per user keyed by object id.

## 6. Views

Decided in [VIEWS.md](VIEWS.md) section 6: sessions and server-side containment of many users are the foundation (section 7); peer patches are planned and presence is built (section 7, R-PIN-13). Section 7 also names the extension points: `ViewStore`, `ScratchLayer`, `SessionPolicy`, `PresenceProvider`, `ConflictView`, `Compactor`, and `Session::openChannel` (which answers `not-supported` until the channel exists).

Source already on screen when access to it is refused is kept and marked as no longer readable, not removed (owner, 2026-12-08): a passing refusal
does not blank a reader's page. Removing it at once stays open as a choice for a host ([provider seam plan](clean/provider-seam/plan.md) P1).

## 7. The Sub0 libraries

| library | decision |
|---|---|
| **Sub0Platform** | adopt in the tools (`app/`, `serve`, the CLI: files, locks, processes, per-user directories, `net`), **not in the core**, which stays pure. Sub0Canvas is its second C++ consumer (its test helper `check.hpp` already comes from it) |
| **Sub0Log** | diagnostics of `serve` and the CLI; its segment and merged-reader design is the model for the event log, and Fabric's seed |
| **Sub0Pub** | optional, if `serve` grows several in-process listeners; durable subscriptions stay inboxes with cursors (BACKBONE.md 3.4) |
| **Sub0Pipeline** | the tools only, at V4's check runs and S3's parallel indexing |
| **Sub0MemPage**, **Sub0TieredCache** | at S2 and S4 only if S0's numbers show the index outgrowing memory (mapped, paged index segments and logs; frozen per-blob block tables) |
| **Sub0Perf** | the performance tooling (benchmarks, the gate, the metrics check), in its own repository, fetched through CPM for its tooling only at a pinned commit |
| **Sub0LlmModelRegistry** | the pattern (immutable versioned folders with a manifest) for the policy registry (BACKBONE.md 14.4), not the code |

**The library is modules** (owner, 2026-11-30: "make the modularization a part of the design, and instill it into the build process for area test and bench
gates"). Design and rules: [MODULES.md](MODULES.md). One list (`cmake/modules.cmake`) drives the targets, the include and link checks, the test labels
and the area gates, so none of them can drift from another. To make the list true, layer data, the snapshot writer and the layer rendering left
`doc_layers.cpp`, which ended the cycle between the store and block identity.

## 8. Moved from Sub0Squad, and what stays

Moved (done): `applyCanvasReply` became `applyReply` (atomic by construction: the canvas is worked on as a copy and committed only on success; before, whole files were written before a later edit could fail); turn control (`turn_control.hpp`: joining cut-off
replies, runaway and overrun detection, the continuation prompt); the recorded-reply corpus (30 cases, `fixtures/replies`, `test_replies`, which also checks the canvas itself is unchanged after a refusal); turn control's tests; block 4, the skeleton block and the
canvas model check (`test_views`, `test_canvas_model`). **Stays in Sub0Squad**: the fork harness and throughput model, the runaway policy's use in the streaming loop, `applySectionSignature` and `compileFindings`, the platform tests, and `run-v11-test-app-reply.txt`
(its platform test reads it). What Sub0Squad does is a pull request after a tag here ([INTEGRATION.md](INTEGRATION.md)).

## 9. Still open

| question | arms | when it is decided |
|---|---|---|
| Should a replay parse each changed file from its last tree? (2026-12-08) | provisional: no, every text is parsed whole. For: an outline, and so a block id, is a function of the text alone, whatever was read before it; tree-sitter does not promise that a reparse from an edited tree equals a fresh parse, least of all around errors. Against: parsing is most of a replay (0.8 of 1.03 s for 200 commits over 2e4 generated lines), and reparsing the 472 modified texts of a 200-commit stream took 66 ms against 655 ms (trees equal in all of them), with a tree held for each file in scope | when history browsing needs it (BACKLOG), by a differential over real histories, broken intermediate states included, and a bound on the held trees |
| Should the `fast-import` that writes a log batch also move the ref? (2026-12-09) | provisional: no, it builds the commit and `update-ref` moves the ref. For: an explicit compare-and-swap against the commit that was read. Against: one process more; `fast-import` refuses to move a ref off its own history, which for an append-only stream is nearly the same guard, but would carry a rewound ref forward again | when an edit's latency matters enough to want the process, by the log's race and damage tests |
| How far must block ids agree across replays? (owner, 2026-12-08: an MVP now, a review later) | provisional: a shared seed where a replay starts, then the commit id. For: replays agree on what neither moved nor re-signed between their starts, at no cost. Against: a block born between two starts differs, and committing changes an uncommitted block's id. Other: replay to each block's birth (full agreement, needs a saved index); ids local to one replay; the mechanism chosen in the repository's config | the [identity modes](sessions/identity-modes.md) review |
| What revives a retired id? (owner, 2026-12-08: require a similar body; consider explicit move and break; perhaps a config option) | provisional: across files a similar body is required, in the same file name and signature are enough. For: unrelated functions stop inheriting items. Against: a move with a rewritten body is a new block. Other: same file only; a per-repository setting; explicit move and break records | the same review |
| HTTP/2 route (W4) | browsers speak HTTP/2 only over TLS, and Platform's `net` has no TLS or HTTP/2 framing: a local certificate plus either a vetted library (nghttp2; each dependency approved on its own) or own framing; on plain loopback the viewer runs HTTP/1.1 | at Fabric W4, by K0's budgets measured on both versions |
| Which store proof of concept (git notes or SQLite) is promoted, if either | by the budgets of section 5 | after both pass the contract suite |
| The remaining `std::optional` to `std::expected` conversions (`parseTargetKind`, `parseState`, `parseDeltaForm`, `holderOf`, `conflictSince`, `textAtPin`, `DocumentSource::changes`/`resolve`, `RevisionIndex::carry`) | each has one failure cause today and callers that already hold the reason; converting breaks a signature | the owner, one function per change |
| Whether the mock-squad consumer test moves from `full` to `smoke` | about 32 s the first run, 1.3 s after | the owner |
| Block-list shape in the viewer, event-log window, policy registry | the register in BACKBONE.md 14.3 | by K0's numbers and the first policy that needs a second arm |

### Provisional choices (open for reassessment)

Work goes on with the choice in the second column (AGENTS.md: do not stop at an open question). Each stays open until the evidence in the last column exists.

| question | provisional choice | for it, and against | the other arm: for it, and against | what settles it |
|---|---|---|---|---|
| Is a doc comment above a declaration inside its block's span? (owner, 2026-12-09: inside by default; perhaps a config option) | inside, by default (built, S73): the comment lines directly above a declaration (and its attributes), with no blank line between, are part of its block. A comment on the line of earlier code is not | for: a block and its documentation fold, move and edit together, and R-BLK-6 holds. Against: the span grows, so the lines a stored log recorded for a block differ (ids hash the signature and path, not the span, so they hold), and a file's leading comment directly above its first declaration is no `#header` fold target | outside, as every language read it before: spans stay as they were. Against: a fold or an edit of a block leaves its doc comment behind, and R-BLK-6 reads wrongly | the config option (a per-language `docComments: inside or outside`, built), and the backlog items: whether the brief line is part of a folded one-line form, and doc comments as a layer a canvas can show, merge and hold apart from the code |
| Does a snapshot take in files whose language only the content shows? (owner, 2026-12-09: a config option, off by default, room for other modes) | off: a snapshot chooses its files by path (S54), and a scoped history read recognises a script from its text; the setting `snapshot.contentLanguages` (built) turns on `extensionless` | for: a snapshot stays cheap on a large repository, with no blob read to decide a file is a candidate. Against: an extensionless script is never a snapshot's | a mode that reads such files (all of them, or only where the policy names the language), as a setting: for it, scripts are found. Against: a blob read per extensionless file in every turn | the cost of the read on a repository with many extensionless files, and a use for a further mode (all files, or only where the policy names the language) |
| What ref is Sub0Platform? (2026-12-08) | `main`: `app/` starts git with its runner, which no release holds yet | for: one process runner in the family, with its Windows code in one place. Against: a new build directory takes whatever `main` is that day | keep a runner here and pin `v0.2.0` until a release: for, a fixed ref; against, two runners, and no child held open for git | a Sub0Platform release, which is the owner's step |
| Where are `extension-1`, `view-spec-1` and the provider seam defined? ([brief](sessions/canvas-front-door.md)) | here, offered to Fabric as W7's content; no consumer copy | for: the shell is the first implementation and can be proved on a fixture. Against: shared contracts are Fabric's, so a later move is possible | in Fabric first: for, one home from the start; against, a contract before any implementation | agreeing it against W7 and the panel contract in MODULES.md, before FD5 |
| The first HTTP provider: Fabric W4, or the consumer's own server made concurrent? | the consumer's own server, replaced by W4's transport when that is built | for: following does not wait for W4. Against: a second hand-rolled server for a while, which section 5 set out to avoid | W4 first: for, one `http` module; against, the milestone waits on it | W4's schedule when the server work starts |
| Where the directory provider keeps same-turn source history | Provisional: a scoped source publication event names a validated source body by content ID | Reuses admission, sealing, and archive ownership. Full snapshots can repeat unchanged bytes across publications | A separate directory catalog could replace heads quickly. It would need separate admission and archival consistency | Compare a retained production run against a source-delta or indexed Git-backed capture |
| Is `serve` the writer of source publications? (2026-12-07; the plan said it would be) | no: `scope publish-source` appends them itself, and `serve` reads them | for: a producer needs no running server, and [pins](QUERY.md#pins) last because the records are retained, whoever wrote them. Against: each publication opens and scans its reserved segment | `serve` as the persistent writer, the command forwarding to it. For: one open segment, no scan. Against: a discovery file and a forwarding protocol, and a second path when no server runs | the first producer that publishes often enough for the scan to show |
| Where do saved views live? | a bare repository of the catalog's own, not the repository a view reads | for: the lab's definitions name logical mounts, not one repository, and publishing writes nothing into a project. Against: a team's views do not travel with its project | the project's own review log. For: they travel with the code. Against: a definition over several mounts has no one home | the first team that wants its saved views in a project |
| Who reads the earlier revisions of a saved view whose readers are widened? (2026-12-08) | whoever may read the id now | for: one rule per id, and a view that references an old revision keeps working for new readers. Against: widening shows what was written for fewer | readers recorded per revision. For: nothing written for few is ever shown to more. Against: references break for readers added later | the first definition whose history should stay narrower than its head |
| Presence derived from claims, and `presence@1` | claims stay; `presence@1` only adds where someone is looking (built: `serve` answers both in `peers`) | for: nothing recorded changes. Against: two sources for "who is here", and presence reaches only the sessions of one server, which all speak as its one `--as` actor | presence from claims alone: for, one source; against, a claim names no position | FD10's design against BACKBONE.md and AUTHORING.md V5 |
| What names the annotation document, and where do reader cursors go? | committed `.sub0canvas/config.json`, else `main`; `sub.*` events only in the never-pushed namespace | for: every clone agrees. Against: a repository that wants two documents must configure it | the repository folder's name. For: no file. Against: two clones in differently named folders hold two documents | package 08's two clones (in differently named folders); the first repository that needs a second document; a reader who wants one cursor on two devices (reopens the cursor half) |
| A kind the identity policy drops (2026-12-08) | its blocks are held unplaced | for: narrowing and widening again gives the same ids, and no item is orphaned by a setting. Against: held ids accumulate in the index | retire them. For: one end state. Against: a config edit orphans comments | a policy that is changed often enough for the held ids to show in the index's size |
| How deep do identities go? (owner, 2026-12-08: build the limit, unlimited by default) | no limit unless the config sets one for a language | for: nothing changes until tuned. Against: a large data file that is opted in gets an identity per property | a default limit per language (data at 2, headings at 3). For: bounded from the start. Against: a number chosen before any use of it | documents whose identities are too many to be useful, and the depth that fixes them |
| Functions and methods as separate choices | not split: a provider's kinds as it declares them (Python has no `method`) | for: no provider version changes. Against: a document cannot carry functions but not methods | split in each provider | a document that wants the split |
| Where is the identity policy set? | the committed config alone, read per revision; no command-line flag and no store event | for: every clone derives the same ids from the same commit. Against: trying a policy needs a commit or `snapshot --worktree` | a flag, or the store's first events. For: no commit. Against: two readers could hold two identity spaces | a document with no repository to hold the config |
| May annotation refs be pushed to a public remote? | no: local and local-bare-remote only | for: nothing is published by accident; the private-name check reads branch commits, not these refs. Against: no sharing between machines through the forge | push behind a content guard in the pre-push gate. For: sharing with no server. Against: published text cannot be recalled; the guard does not exist and the forge is not known to accept the refs | a real round that needs a second machine, after the guard has tests; the push itself is the owner's to confirm |
| Does `sub0canvas review` have a default actor? | no: `--as` is required (the design named `agent/cli`) | for: no event is attributed by accident. Against: one more argument on every command | default `agent/cli`. For: shorter by hand. Against: two agents that forget it share a writer and hide each other's comments | hand use of the command finding the argument a burden |
| How does a frontier stay small as writers accumulate? | it does not: one entry a writer that ever wrote, about 73 bytes each with a 16-character clone id (the `frontier of N writers` metrics: 765 B at 10, 7,335 B at 100) | for: exact, and nothing to decide while writers are few. Against: every acknowledgement and last inbox page grows with the writers | fold writers that have been quiet into the floor. For: bounded. Against: a late event from a folded writer is silently counted as seen | the first document with more than about 50 writers |
| Are timing baselines committed, and what names them? | committed from the main checkout, named by platform specification (`tools/platform-id.mjs`) | for: the accepted-change log survives and travels to every clone; Sub0Perf's gate turns itself on where a committed baseline matches; no machine name is published. Against: the numbers mean nothing on other hardware; the CPU model is published; two machines of one specification, or two compilers on one, share a file | local-only, untracked. For: nothing about the machine is published. Against: a new clone has no gate and no history; accepted regressions lose their reviewed reason | a second platform that records baselines; a comparison across compilers on one platform (the replay row read -61.6% on the first gate after build/default went from MSVC to GCC; the cause is not established); Sub0Perf recording the toolchain and owning the naming rule |
| When is a C or C++ outline partial? ([spec](clean/block-discovery/spec.md) S29) | only for an error that can change which blocks exist or where they end: a missing brace, an error whose text holds a brace, damage in a definition's header; declaration macros and errors inside a body leave it complete | for: a macro statement with no `;` is common in real code and changes no block, so the file keeps its `SYMBOL` edits and its identities retire normally; on one-line damage only 2 of 210 files lost a function silently. Against: a rule over error shapes, which a new grammar release can change | any error node makes it partial. For: never wrong about completeness. Against: on the private sample 113 of 503 valid files (22%) were partial, refusing edits and holding identities for nothing | identity events over a real edit history of C++ files with the provider registered: an identity retired by a silent loss would show it |
| May a hosted assistant run the optional agent stages over a private extraction? ([scale-extraction.md](sessions/scale-extraction.md) D1) | no: a local model, or no agent | for: closed-source text is never uploaded. Against: local quality and throughput are unmeasured | a hosted model. For: likely better digests and claims. Against: uploads closed-source text, which AGENTS.md forbids | the local model's reject rate on the first extraction; only the owner can change the upload rule |
| Separate modules into build targets here, or into repositories of their own? ([MODULES.md](MODULES.md) section 4) | targets here; a repository only when a second consumer of the same mechanics exists | for: the build guards the boundary with no version or pin to keep. Against: a consumer still fetches the whole repository | split now. For: a consumer takes only what it uses. Against: releases and pins for parts with one consumer | a second consumer of one part; Sub0Squad's fetch or build cost becoming a complaint |
| Does a push time the changed modules' benchmark rows? ([TESTING.md](TESTING.md), "Area gates") | no: the area timing gate is run by hand before the push (AGENTS.md), and the hook keeps Sub0Perf's budgeted gate | for: a push stays within the quick budget, and a change to a low module does not time every row. Against: it can be forgotten, and the budgeted gate may not pick the changed rows | the hook runs the area timing gate. For: nothing to remember. Against: a second timing run per push; history, claims and store rows take minutes | how often a regression reaches `main` that the changed module's rows would have shown; Sub0Perf taking a list of rows its gate must measure |
| What of the library may `app/` see beyond its public headers? (2026-12-08) | the headers in `lib/internal`: JSON writing and reading, the request envelope, a block as JSON, line and UTF-8 scanning. Rules about the data (what a reader may see, a scope's layers) are public functions | for: the compiler holds the line, consumers get no new interface and no simdjson. Against: a third place for headers, and an internal one changes with no interface to keep it stable | publish them: for, two places only; against, consumers build against JSON internals and simdjson | a tool outside this repository that wants what `app/` does with them |
| May a module's tests use more than the module? | yes, through a declared `TEST_DEPENDS`; the module's own closure program stays strict | for: no assertion was moved or rewritten when the boundaries came in. Against: an area's tests no longer all prove the module stands alone | move every cross-module case into the higher module's tests. For: each area is pure. Against: cases leave the subject they test | the first time a `TEST_DEPENDS` hides a dependency that mattered, or an area's tests become slow to build because of one |
| Does a block's one-line folded form show the brief line of its doc comment? | no: the folded form shows the signature line, as before; the comment is inside the span and folds away with the body, and the `docComments` setting does not change that | for: the one-line form stays one line of the declaration, with one rule for every language, and nothing in a stored log changes. Against: a reader of a folded file sees no description of what a function is for | yes, the first sentence of the comment after the signature: for it, the folded view reads as a table of contents; against: a comment has no grammar to say which line is the brief (a `@brief` tag, the first sentence, a Rust `///` line), so each language needs a rule and the folded line gets long | a reader's use of the folded view (does an agent open a block to learn what it is for?) and a count of how many declarations in real code have a comment worth showing |
| Are doc comments a canvas layer that can be shown, merged and held apart from the code? | not built; the shape if built: a derived `comments` layer, one item per block with a doc comment, anchored to the block, with the comment's lines as its text, produced by the snapshot from the same comment ranges the `docComments: outside` setting uses | for: a canvas can show the comments of the functions of interest and merge them with other layers without the code; the span of a block stays only code under `outside`. Against: a second copy of text that is also in the file, and a layer item per declaration, which grows the layer by the declaration count | no layer, the setting alone (built): for it, nothing to keep in step with the file; against: no way to hold the comments apart from the code beyond reading a file under `outside` | a consumer that needs the comments of chosen functions without their bodies (the squad's review round is the likely first), and the layer item's size budget on a real repository |

**Provisional (2026-12-23).** A graph's pixel size is its author's: the node budget is the bound, since a pixel cap would need layout metrics the contract does
not hold (against: a deep chain draws very tall; settles it: a real view that does). `detailFormat` is an open value, drawn as plain text when unknown, so a
producer can add a format without a store change (against: a misspelling is kept silently). Item numbers are the producer's to keep distinct; the store
does not check them (settles it: a consumer that was misled by a repeated number).

## 10. Agent review (2026-11-30)

From a review of the first agent command-line plan against the code. The contracts are in [AGENT_REVIEW.md](AGENT_REVIEW.md); the work is in
[sessions/agent-review/](sessions/agent-review/README.md). The rows marked *provisional* are in section 9's table of choices open for reassessment.

| decision | reason | seam |
|---|---|---|
| A git-ref segment is a chain of commits, one per batch, at a fixed ref depth with encoded names | a ref to a blob cannot move on a remote without force, keeps no history and has no `<ref>:<path>`; section 5 already forbids a commit per event; a `/` in a name would nest one document's refs in another's | the `Log` interface and its contract suite |
| A writer is `{clone id, actor}`; the actor is also recorded as data | one actor on two devices would otherwise be two writers on one segment | `WriterId` |
| Review commands are a pure `review-1` handler in the library; the command line and `serve` both call it | R-AUTH-5 asks for the same commands; logic behind argv could not be reused or tested in-process | `ReviewCommands::handle` |
| Authored comments are put one at a time (`Store::putItem`), keyed by writer and log position | `putLayer` reconciles a layer and would close every other open comment; a hash with numbers removed would merge different comments | the request's `key` |
| Per-writer acknowledgement (`frontier-1`) comes before the review commands, so also before any cross-device use | a late event can sort below a single lamport cursor and never be delivered; `review-1` should not ship the single value and then change | `sub.ack@2` |
| The agent command line runs ahead of V1a and V1, opening the log itself | the owner approved the full command line with the git-ref backend; AUTHORING section 3 already allows the direct mode | `serve` wraps the same handler |
| The git ref store is built in `app/` first, to Sub0Fabric's `fabric-ref-1`, and moved there at W6 (section 11) | it has a user now; the contract suite makes the move checkable | the contract suite |
| The tests use Sub0Fabric by downloading it and compiling its pure sources (`DOWNLOAD_ONLY`, pinned by commit); nothing else links it | the contract suite runs now, without first aligning the family on one Sub0Platform tag, and a consumer gains no dependency | `sub0canvas_fabric_contract`, `CPM_Sub0Fabric_SOURCE` |
| `sub0canvas_io` links Sub0Platform (`FileLock`); the library does not (section 7) | the writer lock must be released by the operating system when a process dies | `GitRefDocument::lock` |
| `runGit` removes the variables that name a repository from the child | inside a git hook `GIT_DIR` wins over `-C`, which would send a ref write into another repository | `test_review_cli` |
| A review inbox gives its frontier only with its last page | acknowledging an earlier page's frontier would mark unshown items as seen | the `review-1` response |
| *Provisional:* `sub0canvas review` has no default actor | an unnamed command is another writer, and the agent's own inbox then reports its replies as someone else's | `--as` |
| *Provisional:* the document name is committed configuration (else `main`), and `sub.*` events go only to the never-pushed namespace | a folder name differs between clones; cursors are per-reader state (section 2) and no per-user state directory exists yet | `.sub0canvas/config.json` |

## 11. The substrate and its contracts (2026-11-30)

From the [reuse and substrate review](reviews/2026-11-30-fabric-substrate.md); the owner agreed its four recommendations, to follow the family's conventions, and
asked for the shared contracts to be settled.

| decision | reason | seam |
|---|---|---|
| **The shared contracts are Sub0Fabric's** ([CONTRACTS.md](https://github.com/CraigHutchinson/Sub0Fabric/blob/main/docs/CONTRACTS.md)): record bytes, the log, the two cursors, stream names, the git ref store and the request envelope. Sub0Canvas owns what records mean. The core still links no Fabric code: where the core implements a contract it proves it with the shared vectors | two repositories were about to write each of these differently | `conformance/`, `checkLogContract` |
| Two cursors, not one: `cursor-1` is a position in one store; `frontier-1` is what a reader has seen, and is what an acknowledgement records. This replaces the review's C2 | a position means nothing in another store, and one writer's shared and private stores each have their own | `sub.ack@2` |
| Sub0Canvas is **MIT** ([LICENSE.md](../LICENSE.md)), as Sub0Pub and the rest of the family are | the substrate's packages are MIT; with no licence nobody could reuse anything outside `protocol/` | |
| The git ref store is built in `app/` first, against the contract from its first line, then moved to Sub0Fabric when a second consumer needs it (the family's forge rule) | agent review uses it now, and the move is then a move of files | the contract suite |
| The shared structure checks (module lists, include and link checks, test labels) will live in the family's `.github` repository, under `tools/` | one implementation; a repository without benchmarks should not fetch performance tooling for an include check | each repository keeps only its list |
| The three copies of the JSON helper stay until those shared checks are done | about 100 lines each, and sharing them adds a dependency edge for little gain; Sub0Platform gains no simdjson | |

## 12. Outlining, sources and edit bounds (2026-12-03)

| decision | reason | seam that keeps it revisable |
|---|---|---|
| Python is outlined by the tree-sitter provider (`treesitter-python`), which becomes the default and replaces `indent@3`; no lexical layer of our own is written beyond small cutters for damaged text ([design](clean/block-discovery/design.md) D5) | exact on valid files, and with our recovery better than `indent@3` on damaged ones, with no patch of its sources | `OutlineProvider` and `Languages`; the provider name is recorded in snapshots |
| tree-sitter is the one, default way to read a file's structure, for every language (owner, 2026-12-03: "it makes sense to be the default, singular common approach as the library covers all+more than we expect to need"). Measurements set the order and what to fix, not whether; the hand-written readers go ([design](clean/block-discovery/design.md) D1) | the most general answer; one mechanism to keep | `OutlineProvider` and `Languages` |
| C and C++ are outlined by the tree-sitter providers (`treesitter-c@1`, `treesitter-cpp@1`), which replace `braces@5` for those languages; names are qualified by namespace and class (`calc::Parser::run`) ([spec](clean/block-discovery/spec.md) S28) | on one-line damage tree-sitter keeps 89 to 100% of the other functions against 49 to 88% for `braces@5`; the identity migration gate retired none | `OutlineProvider` and `Languages`; snapshots record the provider, so an index reconciles the change (R-BLK-10) |
| A one-line constructor with a member initialiser list and no `;` (`P(int n) : n_(n) {}`) is a block, named by its class (2026-12-07) | every definition is a block; the C++ provider finds it with no rule of its own. The generated calculator attempts gain one block and one identity event | the provider's projection (`c_family_provider.cpp`) |
| The path hints at a file's language and the content decides it, for files and for regions inside them ([spec](clean/block-discovery/spec.md) section 3) (owner, 2026-12-07: "extension is a hint, the files content is the truth"). `.h` starts as C++ and `.c` as C; C++ syntax moves either to `cpp`, and a C++ keyword used as a name moves `.h` to `c` | C++ is built from `.c` files and headers serve both; three libgit2 headers that name things `new` and `namespace` could not be read as C++ | `Languages::sign` and `alias`, data a client adds |
| tree-sitter is the canvas's own dependency: private to it, in no public header; a consumer changes nothing | outlining is the canvas's domain | the provider seam |
| libgit2 stays, beside the Git CLI: neither replaces the other (2026-12-08, [measurements](GIT_SOURCE.md#both-backends-stay-2026-12-08)) | performant reading of local git clones is a goal for the canvas data source; libgit2 reads fewer repository formats than git | `DocumentSource` and `GitAccess` |
| Folder and file blocks are hard bounds for a contiguous edit; blocks inside a file are soft ([FOLDING.md](FOLDING.md) 15) | encapsulates work and limits where the tree can be broken | virtual blocks are open; provisionally a bound for a writer assigned or claiming a store-record region (FOLDING.md 15) |

### Reply framing and whole-file writes

The reply parser recognizes complete control lines at column zero and validates framing before applying any operation,
including in partial mode. An ordinary `=== FILE: path ===` block ends at the exact `=== END FILE ===` line and must be
the last block. An earlier control line or a SEARCH delimiter makes the reply invalid. A FILE body cannot change the
operation into SEARCH, which has its own EDIT header.

For literal protocol text in a file or for a FILE followed by another block, the header is
`=== FILE: path BYTES n ===`. The unsigned decimal count binds exactly the bytes after the header line. If those
bytes do not end at a line boundary, a separator newline follows and is excluded from the file. The exact END FILE
line follows. Payloads preserve blank lines, CRLF and missing final newlines, and can be empty. The literal payload
does not pass through edit-row cleanup. In a plain FILE, a known copied view row is refused.

A plain terminal block keeps common model output simple. A model emitting multiple files can use
`=== FILE: path UNTIL token ===` and `=== END FILE token ===`, choosing an ASCII token whose end-marker line does not
appear in the body. The token uses letters, digits, underscores or hyphens. All other lines are payload. The byte count
remains available to programmatic callers that need to represent files without a terminating newline. The recorded cases for an unclosed fenced FILE and SEARCH inferred from a FILE now expect refusal.
The owner accepted an independent Astra review of this decision on 2026-12-03.

## 13. Terminal commands and interchange

The owner's direction on 2026-12-04 is to make common terminal and agent actions readable as short commands. An action such as
`sub0canvas fold src/routes.py context` reads the named source and emits the text a caller needs. JSON carries the same operation for
Web, SDK, and other programmatic clients. Native clients can pass typed requests directly. Each form uses the same planner.

The wildcard suffixes in [the folding request contract](FOLDING.md#44-requests) are a provisional convenience. They separate the file syntax from
the outline syntax and collapse target and scope into one operand. The explicit scope form is useful for literal addresses and remains accepted.
Revisit the shorthand when the same commands operate on folders and saved views across multiple repositories.

**Syntax before a write (2026-12-23).** The writer asks CPython to parse a Python result: the Tree-sitter grammar accepts much that is not Python 3 (a
string over two lines, an empty block, uneven indentation), and a port of CPython's rules would be a second parser. Other languages are held to their grammar.

**Writers and claims (2026-12-23).** Section edits, symbol resolution and claims have one implementation, in C++: `sub0canvas edit` and `claim`. Claims work
in a directory with no git repository (the owner's decision), so their log is a file, `.sub0canvas-lock/claims.ndjson` at the repository's top, in a
repository too: a claim guards the files of one working tree, which the branch-named review log does not describe (it changes with `HEAD` and travels to
clones that have other files). A claim names `path#target` and is resolved against the text being written; following a rename needs block identities that
survive the process, which waits for a saved block index ([BACKLOG.md](BACKLOG.md#known-issues-of-captured-blocks)).

## 14. The terminal is the product

The owner's direction on 2026-12-09: the fundamental use is an agent reading a folded view in a text console, and the Web viewer is a presentation aid.

| layer | owns |
|---|---|
| library (`lib/`) | what a view holds: targets, levels, budgets, the walk of a tree, the rows and their roles, the rendered text |
| tool and server (`app/`) | where the text comes from (git, the working tree, a directory), what is too large or binary to show, the command line and the wire form |
| viewer (`src/`) | the reader's settings (which root, which levels, the route) and drawing the rows it is given |

So one root fold has two callers: `sub0canvas fold DIR` prints it and the server's `fold` op over a view answers it, with the same rendered text
(`test/fold-lab.test.js` compares the two). The rejected alternative was the page listing the folders and sending the files it had read: it put reading order,
caps and unread files in JavaScript, and the terminal had no project fold at all. What still crosses the line is in [BACKLOG.md](BACKLOG.md#the-terminal-and-viewer-division).

