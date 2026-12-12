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

## MCP tools in VS Code

The VSIX bundles the Sub0Canvas MCP server. Use a VS Code version with MCP extension providers, such as 1.101 or newer. Install Python 3 on the extension host so `python3` (Linux and macOS) or `python` (Windows) is on `PATH`. The server uses `sub0canvas.executablePath`, `SUB0CANVAS_EXE` or the CLI on `PATH`.

Find **Sub0Canvas** in **MCP: List Servers** and start it. An MCP-enabled agent can call `canvas_info`, `canvas_fold`, `canvas_zoom`, `canvas_edit_section` and `canvas_batch` with an explicit `workspaceRoot`.

After changing `sub0canvas.executablePath`, restart any running Sub0Canvas MCP server from **MCP: List Servers** to use the new executable.

With `vsce` from `@vscode/vsce` on `PATH`, run `npm run package` in `vscode-extension/` to stage the shared server and create a local `.vsix`.

## Antigravity IDE Integration

For full agent MCP tools (`canvas_fold`, `canvas_zoom`, `canvas_edit_section`, `canvas_info`) and the interactive MCP App viewer (`ui://sub0canvas/viewer.html`), see `antigravity/` in [Sub0Canvas](https://github.com/CraigHutchinson/Sub0Canvas).
