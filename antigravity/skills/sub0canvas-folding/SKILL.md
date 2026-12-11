---
name: sub0canvas-folding
description: Use Sub0Canvas MCP tools to inspect and collaboratively edit source code, directories, and Markdown API docs through compact folded views within a token budget.
---

# Sub0Canvas Folding, Progressive Zoom-In & Section Editing

Use the `canvas` MCP tools (`canvas_fold`, `canvas_zoom`, `canvas_edit_section`, `canvas_info`) to stay within a tight 16k context budget and edit sections cleanly in parallel:

1. **Start folded:** call `canvas_fold` with `files` (1–16 workspace-relative paths) or `dir` (workspace-relative directory), `level: "context"` (or `"declarations"` on Markdown for H2 line spans), and `budget: 16000`.
2. **Zoom in on demand (never pass `level: "full"`):** keep `level: "context"` and pass either `target` (e.g. `evaluate(expr)`, `normalize_records`) or a bounded `reveal` (`"12-48"`).
3. **Edit only your assigned section (`canvas_edit_section`):** pass `file`, `target` (your function/class/section name), `content` (full replacement for that section), and `actor`. `canvas_edit_section` acquires a per-file lock, re-resolves current line boundaries, checks syntax before writing, and leaves every other agent's section untouched—so editing separate files or separate sections of one shared file is identical.
4. **Verify readiness:** call `canvas_info` if a fold fails to locate the `sub0canvas` CLI binary.

All paths must be workspace-relative (no `..` or absolute paths).
