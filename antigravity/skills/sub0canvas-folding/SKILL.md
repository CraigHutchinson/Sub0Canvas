---
name: sub0canvas-folding
description: Use Sub0Canvas MCP tools to inspect source code and Markdown API docs through compact folded views within a token budget, zooming into exact symbols or line ranges on demand.
---

# Sub0Canvas Folding & Progressive Zoom-In

Use the `sub0canvas` MCP tools to stay within a tight context budget (especially for 16k-context workers):

1. **Start folded:** call `sub0canvas_fold` with `files`, `level: "context"` (or `"names"` for large files), and `budget: 16000` (bytes, ~4k tokens).
   - Levels from smallest to largest: `line` → `names` → `context` (signatures & headings) → `declarations` → `full`.
2. **Zoom in on demand:** once you see the symbol, function, or Markdown heading you need, call `sub0canvas_zoom` with `file` and either `target` (e.g. `Workflows and Inbox`, `EngineProfile::parse`) or `reveal` (`12-48`).
3. **Multi-file views:** pass up to 16 workspace-relative paths in `files` to budget them together (`--workspace-budget`).
4. **Verify readiness:** call `sub0canvas_info` if a fold fails to locate the `sub0canvas` CLI binary.

All paths must be workspace-relative (no `..` or absolute paths).
