# Agent review: the review commands and the git-ref log

Status: built through the command line (2026-12-07). This is the one home of the contracts the [work packages](sessions/agent-review/README.md) share.
Each built section has an "As built" paragraph, which is current where it differs from the design above it.

The log, the cursors, the stream names, the git ref store and the request envelope are **shared contracts that Sub0Fabric owns**
([CONTRACTS.md](https://github.com/CraigHutchinson/Sub0Fabric/blob/main/docs/CONTRACTS.md); clause ids below are its). This page says what is Sub0Canvas's own and how the contracts are used here. It is the agent half of the V2 slice ([AUTHORING.md](AUTHORING.md) section 7); requirements R-AUTH-1 to R-AUTH-5
([REQUIREMENTS.md](REQUIREMENTS.md)); decisions [DECISIONS.md](DECISIONS.md) section 10.

## 1. What it is for

An agent working on a repository takes part in a review round ([AUTHORING.md](AUTHORING.md) section 1) with no server and no viewer: it reads its inbox, comments,
replies, sets states and acknowledges, and the events travel in the repository's own git storage. It uses the same commands a page will use later (R-AUTH-5), so
`sub0canvas serve` (V1) wraps the command handler rather than replacing the command line.

```
 argv ──▶ app/review_cli ──request JSON──▶ ReviewCommands (lib, pure) ──▶ Store ──▶ MemoryLog (the batch)
              │ lock, anchors, clock                                                      │
              └────────────────── GitRefDocument (replay) ◀── git refs ◀── appendBatch ───┘
```

## 2. The command protocol: `review-1`

`ReviewCommands` (`lib/include/sub0canvas/review_commands.hpp`) is pure, like `query-1` ([QUERY.md](QUERY.md)): a JSON request in, a JSON response out, over a `Store`.
No I/O, no clock, no environment. The envelope is the shared one (contract section 7, E1 to E6), from the module of package 01 that `query-1` uses too: the
schema is `review-1` and `at` is `{storeHead,storeEvents}`.

| op | request members | answer |
|---|---|---|
| `subscribe` | `sub` (id), `owner`, `query?`, `from?` (`start`, the default, or `now`) | the subscription as stored. `query` uses the `SubscriptionQuery` member names (`hiddenTagPrefixes` among them) |
| `unsubscribe` | `sub` | `existed` |
| `comment` | `title`, `body`, `anchor?` (a `SourceAnchor` object), `key?`, `format?` | `key`, `outcome`: `created`, `updated`, `unchanged` |
| `reply` | `to` (a key), `body`, `title?`, `key?` | `key`, `outcome`. The item and its `repliesTo` link are one batch |
| `state` | `key`, `state`, `reason` (required for `done` and `dropped`) | `key`, `state`, `changed` |
| `acknowledge` | `sub`, `frontier` (the value an `inbox` answer gave) | `moved` |
| `inbox` | `sub`, `limit?`, `detail?` | summary first (counts and one line per item), the first `limit` items in full with key, state, anchored text and thread links, `next`, `frontier` (R-AUTH-1) |

The handler is built with the **actor** it acts as (`person/<name>`, `agent/<name>`). The actor is passed to `setState` and `link` and recorded in item data.

**As built** (`review_commands.hpp`, module `commands`; `test_review_commands`):

* `comment` takes `body` and may take `title` (the body's first line otherwise). `subscribe` may leave out `owner` (the actor); its default query is the `review`
  layer. A subscription is its owner's: another actor's `subscribe`, `inbox`, `acknowledge` or `unsubscribe` is `forbidden`. The same query again answers
  `changed:false`. `acknowledge` answers `moved`.
* One operation was added: `list` (`limit?`, `cursor?`, `detail?`), every item of the layer with its state and replies.
* `inbox` leaves out an item that only the reading actor touched, and counts those events as `ownEvents`.
* A paged answer carries `next` (`"<offset>.<events held>"`; `gone` once the log has grown), and **`frontier` only with the last page**: a reader that
  acknowledged an earlier page's frontier would mark items it was never shown as seen.
* A member that the operation does not take, another operation's included, is `unknown-field`.
* Command line only: `inbox --wait [--timeout SEC]` asks again every second until the inbox lists an item (exit 0), or the timeout passes (124, printing the
  empty inbox). Its own writes do not wake it. A refused request exits at once; an unreadable log exits 1. It sees only what the local refs hold: it never fetches.

## 3. The review layer's items

* Layer `review`, source `review`. `LayerItem::kind` is `comment` or `reply`. State is the store's: `open`, `held`, `done`, `verified`, `dropped`.
* **One item is put at a time.** `Store::putLayer` reconciles a whole layer and marks every unoffered open item of the same source `done`, so it must never be used
  for authored comments. The library gains `Store::putItem` (additive): it puts one item, looks for no vanished siblings and never reopens a state by itself.
* **Keys** are `rv-` + `contentId(writer.ns + '\0' + writer.writer + '\0' + std::to_string(head + 1))`: unique per writer, reproducible from the log, never `std::hash`.
  Equal text from two actors stays two comments. A request may give `key` to make a retry idempotent.
* **Item numbers are display only**: a late event from another writer can renumber a layer, so every command addresses items by key.
* **Anchors** (R-AUTH-3): a `SourceAnchor` (anchor.hpp: path, revision, quote with context, block id) is kept whole in `ItemInput.data` under `anchor`; the item's
  `anchors` holds the matching `Anchor{blockId, path, line}` so `paths` and `blocks` subscriptions match it. A line number is never the only address. The command line
  builds the anchor from `path:line` with `makeLineAnchor` at `HEAD`, takes the block id from the revision index, and refuses a path with uncommitted changes (an
  anchor names a commit, and no commit holds those lines).

**As built:** `Store::putItem`; keys are `rv-` and the first 12 hex digits of that content id (short enough to retype; a clash within one document is not
expected, and a request's `key` overrides it). The command line takes the anchor's block id from a revision index of the file at `HEAD`, so a `blocks`
subscription matches; that replay took about 0.15 s on this repository's files with up to 57 commits (2026-12-07, Linux, GCC 15). A round on a clone of
this repository (comment, inbox, edit and commit, reply, state, acknowledge) worked. Its one finding, that `inbox` and `list` reported the line the anchor was
made at, is fixed: on the command line both place each anchor in the [worktree](GIT_SOURCE.md#the-worktree-view) (`HEAD` where there is none) through
the shared resolver (`ReviewCommands::placeWith`). `at` and the summary
line move with the text (`(text gone)` when nothing of it is left, with the made line), a detailed item adds the resolution as `placement`
([resolver.hpp](../lib/include/sub0canvas/resolver.hpp)), and `anchor` stays as made. Placement replays each anchored file once per command, so a page
that spans many files costs that much per file.

## 4. Writers

A `WriterId` is `{namespace, writer}`: here `namespace` is the **source home**, a clone id generated once and kept in the git common directory's configuration
(`sub0canvas.cloneId`), and `writer` is the actor (`agent/<name>`). Two devices acting as the same actor are two writers, so each segment keeps one writer. All
linked worktrees of a clone share the id.

## 5. The git-ref log

The log of A17 and A18 ([BACKBONE.md](BACKBONE.md) section 14.2): the contract's `fabric-ref-1` backend ([contract](https://github.com/CraigHutchinson/Sub0Fabric/blob/main/docs/CONTRACTS.md) sections 5 and 6), built first in
`app/` beside `FileLog` and moved into Sub0Fabric later (decided, [DECISIONS.md](DECISIONS.md) section 11). The commit's tree, the name encoding, compare-and-swap
and the fixed commit identity are the contract's. Sub0Canvas's own part:

* **Two stores** (C5): the prefixes `refs/sub0canvas/<document>` (shared) and `refs/sub0canvas-local/<document>` (private), the document encoded like any name.
  `meta` in `segment.json` holds the document and the producers, what the `canvas-events-1` header line held.
* **Both stores are always replayed.** A private flag only selects where new events go; replaying one would let a writer reuse a lamport value (W2), and `merge`
  would drop one of the two events.
* **A consistent cut** (C3): a replay reads the tips of both stores, reads them again, and uses them only when the two readings agree.
* **One lock** per document and writer in the git common directory (`sub0canvas/`), using Sub0Platform's `FileLock` (released by the operating system if the
  process dies), held across both stores for a read, stamp and append (W1, W2). Reading takes no lock. A lost compare-and-swap is a refusal: replay, stamp again.
* **Atomicity** is `whole` (L11): an item and its `repliesTo` link are one batch and arrive together.
* **Git** is driven by one `git fast-import` for a batch's commit (under a fixed tool identity; it moves no ref), `git update-ref <ref> <new> <old>`
  to move the stream, and `git hash-object -w` for a body; reading is
  `git for-each-ref` at the exact depth, `git rev-list`, and one `git cat-file --batch`.
* **Per-reader state stays private**: `sub.*` events (subscriptions and acknowledgements) always go to the private store (A17).
* **Source text stays private**: `canvas.*` events always go to the private store too. A `canvas.edit@1` names texts by content id, and its batch's
  tree holds them as `bodies/<id>`, so git keeps them as long as the stream; an edit whose text is not held is refused. Readers of the contract
  ignore the extra entry; the clause is owed to Fabric's `CONTRACTS.md`.
* **A command's receipt** (`command.receipt@1`) is written in the same commit as what it records: shared only when all of that is, else private.
* **A process that stays up** replays once, then `refresh()` reads only the commits that are new (`readSince`).
* **The tool never touches the network.** It neither fetches nor pushes. Whether annotation refs are ever pushed to a public remote is open
  ([DECISIONS.md](DECISIONS.md) section 9): the pre-push private-name check reads branch commits, not these refs, so a content check must exist first.
* **The document name** is `--doc`, else `document` in the committed `.sub0canvas/config.json`, else `main`. A folder name would give two clones two documents.

**As built** (`app/git_ref_log`, `app/git_ref_document`; `test_git_ref_log`, and `test_fabric_contract`, which runs Sub0Fabric's own contract suite, event
and frontier vectors and name rules against this code): the commit identity `sub0fabric <tool@sub0fabric.invalid>` is passed in the environment. A reply or
state change on an item that the private store holds goes to the private store too, so nothing public refers to a private item. A segment's events are read and
written by `app/event_log_codec`, which `FileLog` uses too; `FileLog::appendBatch` is the contract's atomic batch (crash atomicity `prefix`). Sub0Fabric's
table of implementations (contract section 8) does not list `FileLog`'s batch yet. `sub0canvas_io` links Sub0Platform
for `FileLock`; the library does not.

## 6. Acknowledgement with several writers

`sub.ack@1` stores one lamport value. A comment made on another device without having seen this one's events can sort below it and never appear
([inbox.hpp](../lib/include/sub0canvas/inbox.hpp) says so). An acknowledgement becomes a **frontier** (`frontier-1`, contract section 4, C1 to C4): kind
`sub.ack@2`, payload `{"sub":..,"frontier":{..frontier-1..}}`. `Inbox` returns the frontier of **all** the events the store held when it answered (C4),
`acknowledge` takes it, frontiers of one subscription join (C2), and `InboxReader` filters per writer. A `sub.ack@1` still replays: its `upTo` is a floor under
every writer; a `sub.ack@2` sets no floor. It comes before the review commands, so `review-1` never ships the single value.

**As built:** `frontier.hpp` and `inbox.hpp`. `acknowledge(store, id, position)` remains and means the frontier of what the store holds up to that position,
taken when it is called. A new subscription from `now` records the store's frontier, and a fork of a view copies its parent's.

## 7. The command line

`sub0canvas review <op> [flags]` for one command and `sub0canvas review --stdin` for `review-1` JSON lines, which is `serve`'s command loop in miniature. Common
flags: `--repo <dir>`, `--doc <name>`, `--as <actor>` (default `agent/cli`), `--local`. Output is the response JSON on stdout; messages go to stderr. Exit 0 on
`ok`, 2 on a usage or request error, 1 on an operational one (lock held, git failure, unreadable segment). One command makes one commit per namespace it writes.

**As built** (`app/review_cli.cpp`; `test_review_cli`): `--as` is **required**, with no default, because an unnamed command would be another writer whose
events the same agent's inbox then reports as someone else's ([DECISIONS.md](DECISIONS.md) section 9). `--brief` asks for no bodies; `--body-file` and
`--frontier-file` read a value from a file (`-` is standard input). A command that may write takes the lock; a reading one takes none and writes nothing,
not even the clone id. `sub0canvas review --help` is written to be enough on its own: it is all the [agent smoke](TESTING.md)'s worker is given.

## 8. Not covered

`serve`, the page, suggestions and edits (V3), checks (V4), the scenario runner of [AUTHORING.md](AUTHORING.md) section 6, and any push.
