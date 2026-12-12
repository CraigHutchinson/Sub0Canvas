---
name: sub0canvas-folding
description: Use Sub0Canvas MCP tools to inspect and collaboratively edit source code, directories, and Markdown API docs through compact folded views within a token budget.
---

# Sub0Canvas Folding, Progressive Zoom-In & Section Editing

Use the `canvas` MCP tools (`canvas_fold`, `canvas_zoom`, `canvas_edit_section`, `canvas_batch`, `canvas_info`) to inspect and edit within a tight context budget. **Always pass `workspaceRoot` explicitly.**

1. **Batch-open in one turn (`canvas_fold` or parallel `canvas_zoom`):**
   - `canvas_fold({"workspaceRoot": "/abs/dir", "files": ["spec.md", "code.py"], "open": ["spec.md#Heading", "code.py#fn"], "level": "context", "actor": "worker-1"})`
   - Or zoom individual sections (never pass `level: "full"`): `canvas_zoom({"workspaceRoot": "/abs/dir", "file": "code.py", "target": "fn", "actor": "worker-1"})`.
2. **Edit only your assigned section (`canvas_edit_section`):** pass `workspaceRoot`, `file`, `target`, `content` (full replacement), and `actor`. Named edits accept Python definitions, Markdown headings and certified C/C++ functions; ambiguous or unsafe boundaries are refused. Python replacements are syntax-checked. Claims match exact target strings and do not guard aliases or parent/child overlap.
3. **Combine steps (`canvas_batch`):** reads and edits run in order on staged content. A batch can publish changes to one worktree file; use separate batches for different files. Specify `files` for folds in a mutating batch.
4. **Verify readiness:** call `canvas_info` if a fold fails to locate the `sub0canvas` CLI binary. Named writes require the matching current CLI and source files no larger than 256 KiB.

Paths must stay inside `workspaceRoot` (workspace-relative preferred; in-workspace absolute paths also work; `..` or external paths are blocked).
