# Agent review: the review commands and the git-ref log

Status: **design** (2026-11-30). Nothing here is built. This is the one home of the contracts the [agent review work packages](sessions/agent-review/README.md) share. When a part
is built, its section gains an "As built" paragraph. It is the agent half of the V2 slice ([AUTHORING.md](AUTHORING.md) section 7); requirements R-AUTH-1 to R-AUTH-5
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
No I/O, no clock, no environment. The envelope is `query-1`'s: `{"schema":"review-1","op":..,"id":..}` in; `ok`, `op`, `id`, `at{storeHead,storeEvents}` and either the
payload or `error{code,field,message}` out. Never an exception or an empty reply.

| op | request members | answer |
|---|---|---|
| `subscribe` | `sub` (id), `owner`, `query?`, `cursor?` | the subscription as stored. `query` uses the `SubscriptionQuery` member names (`hiddenTagPrefixes` among them) |
| `unsubscribe` | `sub` | `existed` |
| `comment` | `title`, `body`, `anchor?` (a `SourceAnchor` object), `key?`, `format?` | `key`, `outcome`: `created`, `updated`, `unchanged` |
| `reply` | `to` (a key), `body`, `title?`, `key?` | `key`, `outcome`. The item and its `repliesTo` link are one batch |
| `state` | `key`, `state`, `reason` (required for `done` and `dropped`) | `key`, `state`, `changed` |
| `acknowledge` | `sub`, `upTo` (the value an `inbox` answer gave) | `moved` |
| `inbox` | `sub`, `limit?`, `detail?` | summary first (counts and one line per item), the first `limit` items in full with key, state, anchored text and thread links, `next`, `upTo` (R-AUTH-1) |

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

The log of A17 and A18 ([BACKBONE.md](BACKBONE.md) section 14.2), in `app/` beside `FileLog`, written to lift into Sub0Fabric's git-ref store (backlog item 6, W6).

* **Refs**, at a fixed depth: `refs/sub0canvas/<document>/<home>/<actor>` (shared) and `refs/sub0canvas-local/<document>/<home>/<actor>` (private). Each component
  is encoded: bytes in `[a-z0-9-]` stand, every other byte (upper case, `_`, `/`, `.` included) is `_` and two lower-case hex digits. So no component adds depth,
  and no two names collide on a case-insensitive file system.
* **One commit per batch** ([DECISIONS.md](DECISIONS.md) section 5: never one per event). The tree holds `header.json` (the `canvas-events-1` header line) and
  `events.ndjson` (only this batch's lines, byte for byte as `FileLog` writes them); the parent is the segment's previous tip. History is append-only and checkable,
  an append costs the batch, and the ref moves forward, so it pushes and fetches without force. A ref pointing at a blob can do neither.
* **Writing** is `git hash-object -w`, `mktree`, `commit-tree` (with a fixed tool identity passed by `-c`, so no personal name or address enters the segment), then
  `git update-ref <ref> <new> <old>`: a compare-and-swap that refuses a lost update. This swap is the integrity guarantee.
* **Reading** is `git for-each-ref` at the exact depth over both namespaces, then per segment `git rev-list --reverse` and one `git cat-file --batch` for every
  `<commit>:events.ndjson`. A whole line that is not an event is an error. A segment is an `EventSource` whose positions are dense.
* **Both namespaces are always replayed.** A private flag only selects where new events go; replaying one namespace would let a writer reuse a lamport value, and
  `merge` would drop one of the two events.
* **A lock** per document and writer in the git common directory (`sub0canvas/`), using Sub0Platform's `FileLock` (released by the operating system if the process
  dies), serialises one writer's read-modify-write. Reading takes no lock.
* **Per-reader state stays private**: `sub.*` events (subscriptions and cursors) always go to the private namespace (A17: per-reader state is not shared).
* **The tool never touches the network.** It neither fetches nor pushes. Whether annotation refs are ever pushed to a public remote is open
  ([DECISIONS.md](DECISIONS.md) section 9): the pre-push private-name check reads branch commits, not these refs, so a content check must exist first.
* **The document name** is `--doc`, else `document` in the committed `.sub0canvas/config.json`, else `main`. A folder name would give two clones two documents.

## 6. Cursors with several writers

`sub.ack@1` stores one lamport value. A comment made on another device without having seen this one's events can sort below an acknowledged cursor and never appear
([inbox.hpp](../lib/include/sub0canvas/inbox.hpp) says so). Cross-device use needs a per-writer frontier first: kind `sub.ack@2`, payload `{upTo, frontier}`, where
`frontier` lists each writer's highest seen lamport; `Inbox` returns it, `acknowledge` takes it, `InboxReader` filters per writer, and `@1` stays readable.

## 7. The command line

`sub0canvas review <op> [flags]` for one command and `sub0canvas review --stdin` for `review-1` JSON lines, which is `serve`'s command loop in miniature. Common
flags: `--repo <dir>`, `--doc <name>`, `--as <actor>` (default `agent/cli`), `--local`. Output is the response JSON on stdout; messages go to stderr. Exit 0 on
`ok`, 2 on a usage or request error, 1 on an operational one (lock held, git failure, unreadable segment). One command makes one commit per namespace it writes.

## 8. Not covered

`serve`, the page, suggestions and edits (V3), checks (V4), the scenario runner of [AUTHORING.md](AUTHORING.md) section 6, and any push.
