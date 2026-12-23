# Features: what Sub0Canvas does, and what it is going to do

Status: living. Change it in the same commit as a feature that lands or is newly required. The detail is in [REQUIREMENTS.md](REQUIREMENTS.md)
(what is promised and which test checks it), [USE_CASES.md](USE_CASES.md) (who it is for), [RESUME.md](RESUME.md) (where the work stands) and
[BACKLOG.md](BACKLOG.md) (the order of what is left).

Sub0Canvas is one shared, revisioned working surface for code and the things said about it. People and agents read as much of it as they need, change it
without overwriting each other, and attach what they know to the code it is about. It is a C++23 library with viewers and a command line; a consumer such as
[Sub0Squad](https://github.com/CraigHutchinson/Sub0Squad) runs the agents, the models and the files around it.

This page has three parts, kept apart on purpose: the [current state](#current-state) (in `main` and tested), what is [planned](#planned-none-of-this-is-built)
(none of it built) and the [end state](#end-state) the two lead to. **built** = in `main` and tested; **partly** = usable, with the stated part missing.

## The problems it tackles

| the problem | what the canvas does | use case |
|---|---|---|
| A small model cannot hold the files it edits | folded views: bodies out of the way, open what is asked for | U1 |
| An edit lands on text that has changed, or half applies | revisions and transactions: all or nothing, conflicts named | U1 |
| A model's reply is cut short, runs away or is badly formed | framed replies, refused whole when wrong; turn control | U1 |
| A diagnostic or review note loses its place after a rewrite | stable block identities and layers anchored to them | U1, U6, U8 |
| Several writers on one file overwrite each other | claims on regions and blocks, edits checked against them | U2 |
| Planner, workers, reviewers and owner cannot see one state | an event store with inboxes, claims and notes | U2 |
| "What happened to this function?" | block history across turns and git commits | U3, U7 |
| A review needs a server | review rounds kept in git refs | U6, U7 |

## Current state

### Editing

| feature | status |
|---|---|
| Revisioned files; transactions by lines, insertion or symbol; rebase of non-overlapping stale edits; revert | built |
| Search and replace and line edits with tolerant matching | built |
| Reply parsing and atomic application, with strict framing for whole files | built |
| One contiguous edit stays inside one file | built; the project view's folder and file rows come with that view |
| [MCP tools and editor packages](../antigravity/README.md) for folded reads and staged edits | partly; worktree publication is limited to one file and host discovery still needs in-host proof |
| Turn control: runaway and cut-off replies | built |

### Reading

| feature | status |
|---|---|
| Block outlines by tree-sitter: Python, CMake, C, C++, JavaScript, TypeScript, Go, Rust, Java, C#, Kotlin, Swift, Objective-C, Bash, PowerShell, HTML, CSS, JSON, YAML, TOML, XML and Markdown | built |
| What a file or scope declares, and every place a name is used (`sub0canvas declared` and `uses`) | built: library and command line |
| One folding model over files, regions, classes and functions, with five levels and requests for more | built (library and `sub0canvas fold`); three older string views remain (`foldedViewFor`, `sectionViewFor`, `regionView`) |
| Records shown inline below their lines, and counted on fold lines | partly: placement built; policy and consumer use not |
| Skeletons expanded into files; READ requests by lines or symbol | built |
| A project, folder or file folded to a shared byte budget, with a record of what was folded | built (`foldProject`, `workspaceBudget`) |
| A budget band: under its floor a view raises whole files nearest the focus first (asked, the caller's `nearest`, includes and imports, folders); over its maximum a project view folds files, then closes folders far from the focus; a consumer may price lines in its own unit | built (`FoldSpec`, `sub0canvas fold --floor --nearest`, `canvas_fold`) |
| One writer for agents' section edits, and claims every writer of a directory shares, with or without git | built (`sub0canvas edit`, `claim`; [CLI.md](CLI.md)) |
| A session view keeps what was opened, follows it through edits and renames, and replays it | built in the library (`Session::keepFold`, `foldProject`) |
| A project view over a live canvas, pending edits over it, other sources mounted beside it (`CanvasSource`, `EditedSource`, `CompositeSource`) | built: library |
| Whole units only: a line over 1,000 bytes, a long name or an isolated section is shown whole or left out and said | built |

### Knowing and sharing

| feature | status |
|---|---|
| Stable block identities through edits, renames, splits, merges and moves | built |
| Layers of items with one or many anchors; compiler and test verdicts as the issues layer | built |
| `layered-doc-1` export of a turn | built |
| Event store, file log, subscriptions as inboxes, claims and notes, source anchors | built |
| Pinned and following views, sessions with pending edits | built in the library (no server hosts a session); presence and peers are served, the live channel is planned |
| A query layer over the state | built; answered by `sub0canvas serve` (lines over stdio, bridged to loopback HTTP by `tools/serve.mjs`) |

### History, review and viewing

| feature | status |
|---|---|
| Git as a document source (CLI or libgit2); scoped history; `sub0canvas history` and `snapshot` | built |
| Composed sources: several sources mounted as one tree (`CompositeSource`), and pending edits over one (`EditedSource`) | built |
| Review from the command line: comment, reply, set state, acknowledge, with no server | built; the round across two machines is not yet proved |
| Web viewer for layered documents: layers, block history, anchors, batch fix preview | built; the one change it makes is a confirmed edit of the working tree through `serve` |
| Web and Qt (C++, Python) viewers of a pinned git revision | built; Qt is optional |
| A binary block table and a WebAssembly reader proof | built, opt-in |

How to run each is in the [README](../README.md).

## Planned (none of this is built)

The order that counts is [BACKLOG.md](BACKLOG.md), "Next phase".

| feature | what it is for | design |
|---|---|---|
| **More languages:** tree-sitter grammars as a use appears (PHP, Ruby, Lua, SQL, Dockerfile, diff) | one general, dependable way to find blocks | [plan](clean/block-discovery/plan.md) P6 |
| **Declared and used names:** what a block declares, and where a call of a name occurs (not which definition) | summaries, API audits, integration checks | [spec](clean/block-discovery/spec.md) section 8 |
| **Folding finished:** overlay rows inside the budget everywhere, fold policy and annotations | a view that always fits, chosen the same way every time | [FOLDING.md](FOLDING.md) 9 |
| **Volatile regions:** temporary named ranges, also inside a function | handing out areas of existing code | [FOLDING.md](FOLDING.md) 4.6, 15 |
| **Scratch blocks:** a virtual file or region with a record of who, what and why | a place for shared or pre-integration work that an integrator can judge without reading it all | [FOLDING.md](FOLDING.md) 16 |
| **The project as the only view:** file summaries, a run expanded by address, levels kept in a view's state, the older string views removed. (The root itself is built: `sub0canvas fold DIR`) | one surface for one file or a whole project | [FOLDING.md](FOLDING.md) 11, [BACKLOG.md](BACKLOG.md) |
| **The backbone and portal view:** the viewer as a shell a consumer extends, following a chosen worker | watching and steering a squad (U2) | [the shell](VIEWER.md), [what is left](sessions/canvas-front-door.md) |
| **Authoring:** comment, edit, check and push from the viewer, with agents | working on a project's docs and code where they are read (U7) | [AUTHORING.md](AUTHORING.md) |
| **Change views:** pull requests, spikes and branches as layers, with lineage and block-level conflicts | seeing a topic of many changes as one thing (U12) | [CHANGE_VIEWS.md](CHANGE_VIEWS.md) |
| **GitHub and other adapters:** issues, review comments, checks around the code | a project view (U3) and quality signals (U8) | [ADAPTERS.md](ADAPTERS.md), [BACKBONE.md](BACKBONE.md) |
| **Very large repositories** | monorepos large in lines, files, history and concurrent work (U4) | [SCALE.md](SCALE.md) |
| **Editors and collaboration** | the same layers in a text editor, and several people at once (U5, U6) | [BACKBONE.md](BACKBONE.md) |
| **Further consumers** | a prose-first reader, several repositories together, an agent's long-lived memory (U9 to U11) | [USE_CASES.md](USE_CASES.md) |

## End state

Every view an agent, a person or a tool sees is a view into one project, made by one operation. Only the scope, the focus and the budget differ.

| aspect | end state | today |
|---|---|---|
| source | one `DocumentSource` per view: the accepted canvas at a pin, the attempt's edits over it, and mounts for non-code layers (plans, findings, gate results) | the pieces exist (`CanvasSource`, `EditedSource`, `CompositeSource`); no host composes them |
| scope | project, folder, file, block or virtual block, one syntax for all | project, folder, file and block; virtual blocks are not built |
| budget | a band in the reader's own tokens: everything outside the focus starts as one line, the view grows to the minimum and never passes the maximum | a consumer's cost function (bytes by default); Canvas holds no tokenizer |
| omission | a whole unit is folded or left out and says so; nothing is cut part-way | built for view rows, names and isolated sections; fold labels quote prose as an excerpt |
| persistence | a view keeps its levels and expansions as anchors that move with the code, and can be forked, replayed and audited | built in the library; no server hosts a session |
| delegation | a virtual block (a region, a range or a new file) is handed to one agent with a claim; its view shows the block open and the rest around it folded | claims bind marker regions and blocks; no virtual or scratch blocks |
| writes | every change to project files is a transaction on the canvas; workspaces and products are written out from it | the MCP server writes through `sub0canvas edit`; it and the Web editor share one atomic replace and one claim log, not yet the canvas transaction log |

## What it does not do

* It runs no model, agent or tool, and the library does no I/O of its own: the consumer owns those.
* It is not a compiler or language server. Outlines can be wrong on unusual or half-written text; known limits are in the
  [block discovery spec](clean/block-discovery/spec.md).
* Windows (MinGW) and Linux are the working platforms. macOS does not build yet.

### Saved views and review

The Folding Lab can import named views additively, apply an ordered folding stack through the shared evaluator, save exact bookmarks, and review
or automatically follow publications of a view or its registered geometry index. The local catalog and its limit are specified in
[Canvas view definitions and sessions](VIEWS.md#9-saved-definitions-composition-and-catalog-review).
