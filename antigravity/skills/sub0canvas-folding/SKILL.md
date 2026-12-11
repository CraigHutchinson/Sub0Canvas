---
name: sub0canvas-folding
description: Use Sub0Canvas MCP tools to inspect and collaboratively edit source code, directories, and Markdown API docs through compact folded views within a token budget.
---

# Sub0Canvas Folding, Progressive Zoom-In & Section Editing

Use the `canvas` MCP tools (`canvas_fold`, `canvas_zoom`, `canvas_edit_section`, `canvas_batch`, `canvas_info`) to stay within a tight 16k context budget and edit sections cleanly in parallel. **Always pass `workspaceRoot` explicitly.**

1. **Batch-open in one turn (`canvas_fold` or parallel `canvas_zoom`):**
   - `canvas_fold({"workspaceRoot": "/abs/dir", "files": ["spec.md", "code.py"], "open": ["spec.md#Heading", "code.py#fn"], "level": "context", "actor": "worker-1"})`
   - Or zoom individual sections (never pass `level: "full"`): `canvas_zoom({"workspaceRoot": "/abs/dir", "file": "code.py", "target": "fn", "actor": "worker-1"})`.
2. **Edit only your assigned section (`canvas_edit_section`):** pass `workspaceRoot`, `file`, `target`, `content` (full replacement for that section), and `actor`. `canvas_edit_section` acquires a cross-platform lock, re-resolves current line boundaries, checks Python syntax before writing (other files unchecked), and leaves every other section untouched—so editing separate files or separate sections of one shared file is identical.
3. **Verify readiness:** call `canvas_info` if a fold fails to locate the `sub0canvas` CLI binary.

Paths must stay inside `workspaceRoot` (workspace-relative preferred; in-workspace absolute paths also work; `..` or external paths are blocked).
