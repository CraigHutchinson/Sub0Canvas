---
name: sub0canvas-folding
description: Use Sub0Canvas MCP tools to inspect source code, directories, and Markdown API docs through compact folded views within a token budget, zooming into exact symbols or line ranges on demand.
---

# Sub0Canvas Folding & Progressive Zoom-In

Use the `canvas` MCP tools (`canvas_fold`, `canvas_zoom`, `canvas_info`) to stay within a tight context budget (especially for 16k-context workers):

1. **Start folded:** call `canvas_fold` with either `files` (1–16 workspace-relative paths) or `dir` (a workspace-relative directory), `level: "context"` (or `"names"` for large files), and `budget: 16000` (bytes, ~4k tokens).
   - Levels from smallest to largest: `line` (1 line/file) → `names` (top-level) → `context` (signatures & headings, recommended) → `declarations` → `full`.
2. **Zoom in on demand:** once you see the symbol, function, or Markdown heading you need, call `canvas_zoom` with `file` and either `target` (e.g. `Workflows and Inbox`, `EngineProfile::parse`) or `reveal` (`12-48`).
3. **Verify readiness:** call `canvas_info` if a fold fails to locate the `sub0canvas` CLI binary.

All paths must be workspace-relative (no `..` or absolute paths).
