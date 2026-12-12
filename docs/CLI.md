# The `sub0canvas` command line

The `sub0canvas` executable is the terminal form of the library: it does the
I/O the pure library may not (running git, reading files, writing stdout).
The terminal text is the product ([DECISIONS.md](DECISIONS.md#14-the-terminal-is-the-product)):
whatever the viewer can show or be asked, `sub0canvas` can print and take.
JSON is an interchange form for Web and programmatic clients; all forms map
to the same typed operation in the backbone ([DECISIONS.md](DECISIONS.md#13-terminal-commands-and-interchange)).

This is the one home for the command line. The documents each command
belongs to — FOLDING, QUERY, AGENT_REVIEW, MOCK_SQUAD — describe what the
command means; this file says how to run it. The examples in README are
illustrations, not a second reference: where they disagree with this file,
this file and the code are right.

## Conventions

- A command is `sub0canvas <subcommand> [flags] [operands]`. With no
  subcommand, or an unknown one, the usage is printed and the exit code is 2.
- `--` ends the options: everything after it is an operand, even if it
  starts with `-`. An unknown option is a usage error.
- A failure prints `sub0canvas: <message>` on stderr. Exit codes: **0** the
  command ran, **2** the command could not be understood (a bad flag, a
  missing required argument, an unresolvable revision), **1** the command was
  understood and could not be done (a git failure, an unreadable file).
  `review` states its own codes below; `snapshot` and `history` only ever
  fail with 2.
- `--help` prints the command's own usage where the command has one (`fold`,
  `review`, `scope`). `review --help` is written to be enough for an agent
  on its own.
- Defaults are stated per command. A `--repo` that is not given defaults to
  `.` where the command says so; `snapshot` and `history` require it.

## `snapshot` — a viewer bundle of a repository's recent history

```
sub0canvas snapshot --repo DIR [--rev REV] [--history N] [--worktree] [--max-files N] [--max-file-bytes N] [--] PATHSPEC...
```

Writes a viewer bundle to stdout: a JSON array of `{path, text}` holding
`layers/turn-N.json` (`layered-doc-1`) and `canvas.json`. One turn per commit
that touched the pathspec, oldest first: the last N on REV's first-parent
line, a merge titled by the change it merges. With `--worktree` (REV is then
HEAD) the uncommitted state of the pathspec, untracked files included and
ignored ones not, is one more turn. Block identities are the library's
(`BlockIndex`), carried across the commits, and a `commits` layer anchors each
commit to the blocks it changed. Each turn carries only the events since the
one before (`eventsFrom`) and each text once under its content id (`texts`).
A summary line goes to stderr: turns, files, file-turns omitted at capacity,
unavailable revisions, bytes.

| flag | meaning |
|---|---|
| `--repo DIR` | **Required.** The repository to read. |
| `--rev REV` | The revision to end at. Default `HEAD`. |
| `--history N` | Turns to include. Default 8; 1..200. |
| `--worktree` | Add the uncommitted state as a turn. Takes no `--rev`. |
| `--max-files N` | Files held at once. Default 150. |
| `--max-file-bytes N` | Largest blob or worktree file read, in bytes. Default 200000. |
| `PATHSPEC...` | **Required, at least one.** A view is scoped, never the whole repository. |

A commit whose `.sub0canvas/config.json` cannot be used keeps the policy
before it (a warning goes to stderr); a config that does not parse is an
unusable setting. See [AUTHORING.md](AUTHORING.md) section 2 (a view is
bounded by attention, not data) and [MOCK_SQUAD.md](MOCK_SQUAD.md) for the
consumer contract the bundle satisfies.

## `history` — the identity history of blocks across commits

```
sub0canvas history --repo DIR [--rev REV] [--max N] [--checkpoint N] [--no-follow] [--name NAME]... [--blocks | --blocks-binary | --blocks-native | --blocks-json] [--] SCOPE...
```

Through the git `DocumentSource` and the library's `RevisionIndex`
([BACKBONE.md](BACKBONE.md) section 6). Read-only and local. SCOPE is one or
more files or directories; an identity history is scoped, never the whole
repository. Writes one JSON object to stdout: the revision, whether the
history is cut (a shallow clone), every (revision, path) git could not supply,
the replay's counters, the git commands run, and for each `--name` the ids of
the blocks of that name at REV with their events, each event beside its
revision and that commit's subject. `--blocks` lists the live blocks at REV.

| flag | meaning |
|---|---|
| `--repo DIR` | **Required.** The repository to read. |
| `--rev REV` | The revision to end at. Default `HEAD`. |
| `--max N` | Replay at most this many revisions back from the head. Default 0, which means all; older ones form the baseline. |
| `--checkpoint N` | Checkpoint every N revisions. Default 50. |
| `--no-follow` | Do not follow renames. |
| `--name NAME` | Repeatable. Report the blocks of this name at REV. |
| `--blocks` | List the live blocks at REV instead of the named ones. |
| `--blocks-binary` | Write the versioned binary block table to stdout instead of JSON. |
| `--blocks-native` | Write the native block table to stdout instead of JSON. |
| `--blocks-json` | Write the replay as JSON (requested and indexed revisions, cut flag, unknown paths, live blocks) instead of the history object. |

The `--blocks` forms are exclusive: `--blocks-json` cannot be combined with
`--blocks`, `--blocks-binary`, `--blocks-native` or `--name`; `--blocks-native`
cannot be combined with `--blocks`, `--blocks-binary` or `--name`;
`--blocks-binary` cannot be combined with `--blocks` or `--name`.

## `serve` — the server, over standard input

```
sub0canvas serve [--repo NAME=DIR]... [--as person/<name>|agent/<name> [--doc NAME]] [--archive DIR]
                 [--views DIR [--vouched yes]] [--workers N]
                 [--live ROOT [--source-scope SCOPE] [--feeds DIR]]
```

One request per line on standard input, one response per line, until the
input ends. The requests are the `query-1` envelope ([QUERY.md](QUERY.md#the-server-and-its-sessions);
the Git-backed source is QUERY §10). Flags come in pairs; an unknown flag,
a missing value, or a repeated single-use flag prints the usage and exits 2.

| flag | meaning |
|---|---|
| `--repo NAME=DIR` | Repeatable. A repository the server answers, under this name. |
| `--as person/<name>` or `agent/<name>` | The actor the server writes as. |
| `--doc NAME` | The review document. Used with `--as`. |
| `--views DIR` | The saved-view catalog directory. |
| `--vouched yes` | The actors are vouched. Used with `--views`. |
| `--workers N` | Worker threads. 1..16. |
| `--archive DIR` | Serve a verified directory archive instead of live repositories. |
| `--live ROOT` | A live managed directory root. |
| `--feeds DIR` | Feeds for the live root. Only with `--live`. |
| `--source-scope SCOPE` | The scope whose source the live viewer serves. Only with `--live`. |

## `coverage` — the files no grammar reads

```
sub0canvas coverage [--repo DIR] [--rev REV] [--json] [--] [PATHSPEC...]
```

The files of a revision that no tree-sitter grammar reads (R-BLK-16).
`--repo` defaults to `.`, `--rev` to `HEAD`; PATHSPEC is optional. Prints
one line per language and reader, then `N of M files are read by no
tree-sitter grammar`. A file without an extension is read, to see what it
holds; a legacy reader is marked `-- migrate`. With `--json` the output is
`{"files":N,"coverage":{...}}` instead of text.

## `declared` — what a revision's files declare

```
sub0canvas declared [--repo DIR] [--rev REV] [--json] [--] [PATHSPEC...]
```

What a revision's files declare (R-BLK-13). `--repo` defaults to `.`,
`--rev` to `HEAD`; PATHSPEC is optional. Text output is one line per
declaration: `path:line  kind  qualifiedName  signature  [-- summary]`.
With `--json` the output is `{"declared":[{path, kind, name, signature,
line, first, last, summary?}]}`.

## `uses` — where a name is written

```
sub0canvas uses NAME [--repo DIR] [--rev REV] [--json] [--] [PATHSPEC...]
```

Where a revision's files write a name (R-BLK-14). NAME is the first operand
and is required; the flags are `declared`'s. Text output is one line per
use: `path:line:column  kind  [on qualifier]  [in within]`; files that
could not be read reliably are listed first. With `--json` the output is
`{"name":NAME,"uses":[{path, line, column, kind, qualifier?, within?}],
"files":N,"unread":[{path, why}]}`. A use made by a macro, a string,
reflection or a function pointer is not seen.

## `fold` — a file, a folder or the project, folded

```
sub0canvas fold FILE [LEVEL] [--fold TARGET LEVEL]... [--reveal FIRST-LAST]...
sub0canvas fold DIR [LEVEL] [--fold ADDRESS LEVEL]... [--open PATH#NAME]... [--reveal PATH#FIRST-LAST]... [--rev REVISION]
sub0canvas fold --request < request.json
sub0canvas fold --help
```

The text the viewer draws, from the same call ([FOLDING.md](FOLDING.md)
section 11). A folder, the project or (at a commit) a file of a repository
as one folded view; the tree is `rev`'s, else the working tree's, else
(outside git) the directory's. `fold --help` lists the forms; `fold
--request` reads one JSON folding request (at most 1 MiB) from standard
input and prints the tool's JSON answer. A document request with `structure: true` includes
`structure.scopes`. Each scope gives its canonical `target` and inclusive, 1-based `first` and
`last` lines. An optional `wholeLines: true` certifies that the target owns both boundary lines
apart from indentation and trailing whitespace. An absent flag means the provider has supplied
no such guarantee. See the [block discovery specification](clean/block-discovery/spec.md#1-vocabulary).

Levels: `line`, `names`, `context`, `declarations`, `full`. `context` is
the signatures/headings level. A file folds at `context` unless a LEVEL is
given; a folder, the project or a file folded with `--rev` folds at `names`. Addresses in a folder, as
its output prints them: `DIR/`, `DIR/*`, `DIR/**`, `PATH`, `PATH#NAME`.
Targets in a file: `FILE`, `FILE#*`, `FILE#**`, `FILE#NAME`,
`FILE#NAME/*`, `FILE#NAME/**`. Quote wildcard targets in the shell.

| flag | meaning |
|---|---|
| `--fold TARGET LEVEL` | Repeatable. Fold this target at this level. |
| `--open TARGET` | Repeatable. Open a name or a `FIRST-LAST` range. In a folder, `PATH#NAME` or `PATH#FIRST-LAST`. |
| `--reveal RANGE` | Reveal this range. A file takes `FIRST-LAST`; a folder takes `PATH#FIRST-LAST`. |
| `--root DIR` | The directory the operand is resolved against. |
| `--rev REVISION` | Fold the tree as a commit holds it. A folder or a revision is a tree, so `--file` cannot be used with it. |
| `--file FILE` | Repeatable. Extra files in the same workspace fold; each prints under an `=== path ===` heading. |
| `--workspace-budget BYTES` | Combined content bytes across the pinned files. |
| `--budget BYTES` | Content bytes for a file, at most 1 MiB. For a folder it is the workspace budget, shared by the files shown. |
| `--short-bodies LINES` | Show a callable body in full when its source line count is at most this value; at most 262144. |
| `--format descriptive\|ranges` | How the text is rendered. Default `descriptive`. |
| `--line-numbers all\|nonWhitespace\|folds` | Which lines are numbered. Default `all`. |

## `view` — evaluate a view request

```
sub0canvas view < request.json
```

Reads one JSON request from standard input (at most 1 MiB plus one byte),
evaluates it with the library's `evaluateViewJson`, and prints the JSON
answer. A request that cannot be evaluated prints its error to stderr and
exits 2. The request is a view definition: composition and replay are the
saved-view contract in [VIEWS.md](VIEWS.md#9-saved-definitions-composition-and-catalog-review).

## `review` — take part in a review round

```
sub0canvas review <command> --as <actor> [flags]
sub0canvas review --stdin --as <actor>          (one review-1 JSON request per line)
```

Comments live in this git repository; nothing is sent anywhere. The command
line over `review-1` and the git-ref log ([AGENT_REVIEW.md](AGENT_REVIEW.md)
section 7). Always pass `--as`, your own name: `person/<name>` or
`agent/<name>`. Every command prints one line of JSON. `"ok":true` means it
worked; `"ok":false` carries `error.code`, `error.field` and
`error.message` saying what to fix. Exit code: 0 ok, 2 bad request, 1 could
not run.

| command | flags |
|---|---|
| `subscribe` | `--sub <id> [--from start\|now]` — start following the review; use your own short id. Run once, before `inbox`. |
| `inbox` | `--sub <id> [--limit <n>] [--cursor <next>] [--wait [--timeout <seconds>]]` — what others did that you have not acknowledged. Each item has its `key`. The last page also has a `frontier`. With `--wait`, waits until another actor has written something not acknowledged: exit 0 with it, 124 when the timeout passes first (the empty inbox is printed). Without `--timeout` it waits for ever. |
| `list` | `[--limit <n>] [--cursor <next>]` — every comment and reply, with its state. |
| `comment` | `--body <text> [--title <text>] [--anchor <path>:<line>] [--key <key>]` — a new comment; `--anchor` points it at a committed line of a file. |
| `reply` | `--to <key> --body <text> [--key <key>]`. |
| `state` | `--key <key> --state open\|held\|done\|verified\|dropped [--reason <text>]` — `--reason` is required for `done` and `dropped`. |
| `acknowledge` | `--sub <id> --frontier '<the frontier JSON object from inbox>'` — marks what that inbox showed as seen. Pass the whole object, in single quotes. |
| `unsubscribe` | `--sub <id>`. |

Common flags: `--repo <dir>` (the repository; default the current
directory), `--doc <name>` (the review document; default
`.sub0canvas/config.json`'s `document`, else `main`), `--local` (keep what
the command writes in the private store, which is never pushed),
`--body-file <file>` and `--frontier-file <file>` (read that value from a
file; `-` is standard input), `--brief` (less detail). One round:
`subscribe`, then `inbox`, then for each item: do the work, `reply`, and set
its `state`; then `acknowledge` with the inbox's frontier.

## `scope` — close, archive and inspect a scope

```
sub0canvas scope seal ROOT SCOPE
sub0canvas scope archive ROOT SCOPE DESTINATION [--body ID]... [--snapshot FILE]
sub0canvas scope verify ARCHIVE
sub0canvas scope events ARCHIVE
sub0canvas scope replay ARCHIVE > canvas-replay.json
sub0canvas scope publish-source ROOT SCOPE SNAPSHOT
```

Close a directory-backed scope, archive it outside live roots, or inspect a
verified archive. The `events` command writes one NDJSON event per line in
Canvas merge order.

| command | meaning |
|---|---|
| `seal ROOT SCOPE` | Close the scope. Prints `sealed N segments for SCOPE`. |
| `archive ROOT SCOPE DESTINATION [--body ID]... [--snapshot FILE]` | Archive the scope to DESTINATION. `--body` is repeatable; `--snapshot` reads the source snapshot from a file (it must not be empty). Prints `archived SCOPE to DESTINATION`. |
| `verify ARCHIVE` | Verify the archive. Prints `verified N events`. |
| `events ARCHIVE` | Print the archive's events, one JSON object per line, in Canvas merge order. |
| `replay ARCHIVE` | Print the `canvas-replay-1` document: the publication, its entries, history, source versions, layer cut and touches. The export is refused over 64 MiB. |
| `publish-source ROOT SCOPE SNAPSHOT` | Publish the source snapshot; prints the sequence id. |

A scope name must be a valid scope name, or the command fails.
