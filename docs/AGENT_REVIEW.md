# Agent review: the review commands and the git-ref log

Status: **design** (2026-11-30). Nothing here is built. This is the one home of the contracts the [agent review work packages](sessions/agent-review/README.md) share. When a part
is built, its section gains an "As built" paragraph.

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

## 3. The review layer's items

* Layer `review`, source `review`. `LayerItem::kind` is `comment` or `reply`. State is the store's: `open`, `held`, `done`, `verified`, `dropped`.
* **One item is put at a time.** `Store::putLayer` reconciles a whole layer and marks every unoffered open item of the same source `done`, so it must never be used
  for authored comments. The library gains `Store::putItem` (additive): it puts one item, looks for no vanished siblings and never reopens a state by itself.
* **Keys** are `rv-` + `contentId(writer.ns + '\0' + writer.writer + '\0' + std::to_string(head + 1))`: unique per writer, reproducible from the log, never `std::hash`.
  Equal text from two actors stays two comments. A request may give `key` to make a retry idempotent.
* **Item numbers are display only**: a late event from another writer can renumber a layer, so every command addresses items by key.
* **Anchors** (R-AUTH-3): a `SourceAnchor` (anchor.hpp: path, revision, quote with context, block id) is kept whole in `ItemInput.data` under `anchor`; the item's
  `anchors` holds the matching `Anchor{blockId, path, line}` so `paths` and `blocks` subscriptions match it. A line number is never the only address. The command line
  builds the anchor from `path:line` with `makeLineAnchor` at `HEAD`, takes the block id from the revision index, and refuses a path with uncommitted changes (the
  worktree revision is not built yet, V0).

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
* **Git** is driven by `git hash-object -w`, `mktree`, `commit-tree` (the tool identity passed by `-c`) and `git update-ref <ref> <new> <old>`; reading is
  `git for-each-ref` at the exact depth, `git rev-list`, and one `git cat-file --batch`.
* **Per-reader state stays private**: `sub.*` events (subscriptions and acknowledgements) always go to the private store (A17).
* **The tool never touches the network.** It neither fetches nor pushes. Whether annotation refs are ever pushed to a public remote is open
  ([DECISIONS.md](DECISIONS.md) section 9): the pre-push private-name check reads branch commits, not these refs, so a content check must exist first.
* **The document name** is `--doc`, else `document` in the committed `.sub0canvas/config.json`, else `main`. A folder name would give two clones two documents.

## 6. Acknowledgement with several writers

`sub.ack@1` stores one lamport value. A comment made on another device without having seen this one's events can sort below it and never appear
([inbox.hpp](../lib/include/sub0canvas/inbox.hpp) says so). An acknowledgement becomes a **frontier** (`frontier-1`, contract section 4, C1 to C4): kind
`sub.ack@2`, payload `{"sub":..,"frontier":{..frontier-1..}}`. `Inbox` returns the frontier of **all** the events the store held when it answered (C4),
`acknowledge` takes it, frontiers of one subscription join (C2), and `InboxReader` filters per writer. A `sub.ack@1` still replays: its `upTo` is a floor under
every writer; a `sub.ack@2` sets no floor. It comes before the review commands, so `review-1` never ships the single value.

## 7. The command line

`sub0canvas review <op> [flags]` for one command and `sub0canvas review --stdin` for `review-1` JSON lines, which is `serve`'s command loop in miniature. Common
flags: `--repo <dir>`, `--doc <name>`, `--as <actor>` (default `agent/cli`), `--local`. Output is the response JSON on stdout; messages go to stderr. Exit 0 on
`ok`, 2 on a usage or request error, 1 on an operational one (lock held, git failure, unreadable segment). One command makes one commit per namespace it writes.

## 8. Not covered

`serve`, the page, suggestions and edits (V3), checks (V4), the scenario runner of [AUTHORING.md](AUTHORING.md) section 6, and any push.
