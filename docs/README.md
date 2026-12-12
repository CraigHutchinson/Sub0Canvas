# Documentation index: which document answers which question

Status: living. This page routes by task; what each document holds is listed once, in
[AGENTS.md](../AGENTS.md), "What this is". If a document is missing here, that table is the
complete list and this page is the one to fix.

## Start here

* What does it do, and what will it do? [FEATURES.md](FEATURES.md)
* Where does the work stand, and what is next? [RESUME.md](RESUME.md), then [BACKLOG.md](BACKLOG.md)
* Why is it like this? [DECISIONS.md](DECISIONS.md); the owner's direction verbatim is [DIRECTION.md](DIRECTION.md)
* Who is it for? [USE_CASES.md](USE_CASES.md)
* The compact API map for a consumer or a new session: [Sub0Canvas-summary.md](Sub0Canvas-summary.md)

## Use it

* Run the command line: [CLI.md](CLI.md)
* Set up the [MCP integration](../antigravity/README.md) or the [VS Code extension](../vscode-extension/README.md).
* Consume the library from Sub0Squad, and what changed since v0.5.0: [INTEGRATION.md](INTEGRATION.md)
* What a consumer may rely on, and which test checks it: [REQUIREMENTS.md](REQUIREMENTS.md)
* Which public header declares what: [HEADERS.md](HEADERS.md)
* Drive the viewer, or host it: [VIEWER.md](VIEWER.md); add pages and panels as data:
  [clean/views-and-extensions/](clean/views-and-extensions/README.md)
* Ask the query protocol: [QUERY.md](QUERY.md); pin and refresh views: [VIEWS.md](VIEWS.md)
* Review as an agent: [AGENT_REVIEW.md](AGENT_REVIEW.md)
* Read a local git repository live: [GIT_SOURCE.md](GIT_SOURCE.md); the binary table:
  [NATIVE_PROTOCOL.md](NATIVE_PROTOCOL.md)

## Understand the design

* The whole design: [BACKBONE.md](BACKBONE.md)
* The revisioned document, transactions and reads: [CANVAS.md](CANVAS.md)
* Layers over code, issues and review notes: [LAYERED_DOCUMENT.md](LAYERED_DOCUMENT.md)
* What a view hides, and how an agent asks for more: [FOLDING.md](FOLDING.md)
* The viewer becoming an authoring tool: [AUTHORING.md](AUTHORING.md)
* Pull requests and spikes as layers: [CHANGE_VIEWS.md](CHANGE_VIEWS.md)
* Git, forge and tracker adapters: [ADAPTERS.md](ADAPTERS.md)
* Scale, budgets and measurements: [SCALE.md](SCALE.md); interaction timing: [K0.md](K0.md)
* The synthetic mirror: [MIRROR.md](MIRROR.md); the consumer contract exercised end to end:
  [MOCK_SQUAD.md](MOCK_SQUAD.md)

## Work on it

* Layout, style and the standing rules: [AGENTS.md](../AGENTS.md)
* Prove a change: [TESTING.md](TESTING.md)
* The modules and their boundary rules: [MODULES.md](MODULES.md)
* Pick up a task: [sessions/](sessions/README.md) (one brief per task)

## Clean-room blocks

Captured topics live as blocks under [clean/](clean/README.md): the map is
[clean/BLOCK_MAP.md](clean/BLOCK_MAP.md), the capture loop is [clean/WORKFLOW.md](clean/WORKFLOW.md).
Accepted so far: [layer item](clean/layer-item/README.md),
[block discovery](clean/block-discovery/README.md),
[block identity](clean/block-identity/README.md),
[provider seam](clean/provider-seam/README.md),
[views and extensions](clean/views-and-extensions/README.md).
