# Sub0Canvas Plugin for Antigravity IDE

Parallel integration to `tools/vscode-fold.mjs` (VS Code / Copilot), packaging Sub0Canvas as a native Antigravity plugin (`sub0canvas_canvas` MCP server) with:
- **MCP Server (`bin/sub0canvas_mcp.py`):** exposes `canvas_fold` (files or directory), `canvas_zoom`, `canvas_edit_section` (lock-safe concurrent section editing with a Python AST syntax check; other files unchecked), `canvas_batch` (ordered fold/zoom/grep/ls/read_near/edit/append ops, 1–32, in one call), and `canvas_info` over stdio JSON-RPC 2.0 using the built `sub0canvas` CLI.
- **MCP App (`ui://sub0canvas/viewer.html`):** interactive fold & zoom viewer openable inline, in the side pane (`aux_pane`), or from the sidebar (`global`).
- **Agent Skill (`skills/sub0canvas-folding/SKILL.md`):** compact ~300-token API card teaching agents to start folded and zoom in on demand.

## Build & Install

```bash
# 1. Build the sub0canvas CLI binary
cmake --preset default -G Ninja -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
cmake --build --preset default --target sub0canvas_app -j2

# 2. Install into Antigravity's plugin directory (copy keeps read_file inside ~/.gemini; symlink keeps dev edits live)
mkdir -p ~/.gemini/config/plugins
cp -r "$PWD/antigravity" ~/.gemini/config/plugins/sub0canvas
# (For live local development where agents don't read SKILL.md directly via read_file: ln -sfn "$PWD/antigravity" ~/.gemini/config/plugins/sub0canvas)

# 3. Run the end-to-end MCP test suite
python3 antigravity/test_sub0canvas_mcp.py
```

Set `SUB0CANVAS_EXE` if the `sub0canvas` binary is outside `<Sub0Canvas>/build/default/sub0canvas`.
