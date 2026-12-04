# Follow-up session: agent workspace authoring through Canvas

Backlog: item 25. Design: [AUTHORING.md](../AUTHORING.md), sections 3 and 5; [CANVAS.md](../CANVAS.md).

## Goal

Let a subagent start with an empty sandbox and author a new source file through a Canvas-backed tool, using the existing revisioned transaction model and a bounded workspace view. The agent must not create or edit the file through a host editor tool as a fallback. This brief does not prescribe whether the write adapter is an extension tool, a CLI command, or part of the planned `serve` process; settle that seam before implementation.

## Left

The project extension `.github/extensions/sub0canvas-fold/` exposes `sub0canvas_fold_workspace`, which calls the existing read-only `sub0canvas fold` CLI for files that already exist. A missing path returns `ENOENT`. The pure C++ `Canvas` can apply transactions in memory, but the agent tool has no operation to create a file, apply a transaction to the live worktree, or persist the new revision. Using built-in `create`/`edit` tools would bypass Canvas and would not prove the requested workflow.

HTML is not yet a semantic outline provider ([BLOCK_DISCOVERY.md](../BLOCK_DISCOVERY.md) 4.8); retain explicit source-range reads for the small proof page until that provider exists.

## Done means

* A fresh sandbox contains no target HTML file.
* A configured subagent authors a self-contained HTML page from scratch through a Canvas-backed write path and can reread it as a bounded folded view.
* The write path uses the Canvas revision/transaction rules, validates the workspace-relative target, and reports refusal or persistence errors explicitly.
* The full agent tool trace proves the Canvas-backed write/read path ran and no built-in file creation/edit tool wrote the page.
* A smoke run verifies the page's inline JavaScript and required browser interactions before the full test suite is started.
* The authoring and persistence boundary is documented in [AUTHORING.md](../AUTHORING.md); the project extension and CLI reference that one contract.

## Environment and constraints

Follow [AGENTS.md](../../AGENTS.md). Use the Windows MinGW-w64 UCRT and Ninja build when C++ changes are needed. Do not download or install dependencies without approval. The library remains pure; worktree I/O belongs in `app/` or the designated extension/transport adapter, with one implementation of Canvas transaction semantics. Do not commit generated build output or private paths.
