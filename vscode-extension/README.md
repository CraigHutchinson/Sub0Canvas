![Sub0Canvas](images/banner.webp)

# Sub0Canvas (Alpha)

Layered document folding, progressive zoom-in, and multi-agent section views within a token budget for VS Code-compatible IDEs (Antigravity IDE, VS Code, VSCodium).

> **Alpha / Pre-release status:** Requires the `sub0canvas` CLI on `PATH`, via `SUB0CANVAS_EXE`, or via `sub0canvas.executablePath`.

## Commands

- **Sub0Canvas: Fold Active File** (`sub0canvas.foldActiveFile`)
- **Sub0Canvas: Fold Workspace Folder** (`sub0canvas.foldFolder`)
- **Sub0Canvas: Check CLI Readiness** (`sub0canvas.checkCli`)

## Settings

- `sub0canvas.executablePath`: explicit path to `sub0canvas` / `sub0canvas.exe`
- `sub0canvas.defaultLevel`: `line` | `names` | `context` (default) | `declarations` | `full`
- `sub0canvas.defaultBudget`: byte budget for folded output (default `16000`)

## Antigravity IDE Integration

For full agent MCP tools (`canvas_fold`, `canvas_zoom`, `canvas_edit_section`, `canvas_batch`, `canvas_info`) and the interactive MCP App viewer (`ui://sub0canvas/viewer.html`), see `antigravity/` in [Sub0Canvas](https://github.com/CraigHutchinson/Sub0Canvas).
