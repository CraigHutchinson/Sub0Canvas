---
name: sub0canvas-folding
description: Use Sub0Canvas MCP tools to inspect source code, directories, and Markdown API docs through compact folded views within a token budget, zooming into exact symbols or line ranges on demand.
---

# Sub0Canvas Folding & Progressive Zoom-In

Use the `canvas` MCP tools (`canvas_fold`, `canvas_zoom`, `canvas_info`) to stay within a tight context budget (especially for 16k-context workers):

1. **Start folded:** call `canvas_fold` with either `files` (1–16 workspace-relative paths) or `dir` (a workspace-relative directory), `level: "context"` (or `"declarations"` on Markdown to see per-heading line spans), and `budget: 16000` (bytes, ~4k tokens).
   - Levels: `line` (1 line/file) → `names` (top-level) → `context` (signatures & headings, recommended) → `declarations` (includes Markdown H2 spans) → `full`.
2. **Zoom in on demand (never pass `level: "full"`):** keep `level: "context"` and pass either `target` (e.g. `evaluate(expr)`, `clamp(value, lo, hi)`, `evaluate`) or a bounded `reveal` (`12-48`). `target`/`reveal` already expands the selected section in full while surrounding code stays folded.
3. **Verify readiness:** call `canvas_info` if a fold fails to locate the `sub0canvas` CLI binary.

All paths must be workspace-relative (no `..` or absolute paths).
