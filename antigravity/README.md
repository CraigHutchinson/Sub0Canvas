# Sub0Canvas Plugin for Antigravity IDE

Parallel integration to `tools/vscode-fold.mjs` (VS Code / Copilot), packaging Sub0Canvas as a native Antigravity plugin (`sub0canvas_canvas` MCP server) with:
- **MCP Server (`bin/sub0canvas_mcp.py`):** exposes `canvas_fold`, `canvas_zoom`, `canvas_edit_section`, `canvas_batch`, and `canvas_info` over stdio JSON-RPC 2.0 using the built `sub0canvas` CLI.
- **MCP App (`ui://sub0canvas/viewer.html`):** interactive fold & zoom viewer openable inline, in the side pane (`aux_pane`), or from the sidebar (`global`).
- **Agent Skill (`skills/sub0canvas-folding/SKILL.md`):** compact ~300-token API card teaching agents to start folded and zoom in on demand.

The stdio server supports MCP revision `2024-11-05` and returns that revision during initialization. Clients that request a different revision can continue if they support `2024-11-05`.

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

For a copied plugin, put the CLI on `PATH` or set `SUB0CANVAS_EXE` to its absolute path in the host environment. When run from the source checkout, the server can also discover `<Sub0Canvas>/build/default/sub0canvas`.

Hosts that consume tool results as text can set
`SUB0CANVAS_MCP_COMPACT_RESPONSES=1` in the server environment (drops duplicate
`structuredContent.rendered` while keeping metadata) or
`SUB0CANVAS_MCP_COMPACT_RESPONSES=text` (omits `structuredContent` entirely
when text content is present). Leave the option unset for the MCP App viewer
and clients that read the structured rendering. Setting `SUB0CANVAS_WORKSPACE`
in the server environment also lets callers omit `workspaceRoot`.

Named section writes require the matching current CLI. They accept Python definitions, Markdown headings and C/C++ functions whose outline certifies that they occupy complete source lines. Ambiguous or uncertified targets and files above 256 KiB are refused. A batch can change one worktree file; multi-file publication awaits the transactional store described in [write tooling](../docs/sessions/write-tooling.md). A mutating batch must name files explicitly for folds. Claims are `sub0canvas claim`'s, shared by every writer of the directory (`.sub0canvas-lock/` at the repository's top, else at the directory): a write that changes a line of a section another actor claims is refused, in this server, in `sub0canvas edit` and in `sub0canvas serve`. No git repository is needed. On mixed doc+code `canvas_fold`, open doc headings are left unclaimed while code targets are still claimed. A program that writes the files itself is not stopped, but a file it changed after it was read is never written over.

Isolated folds require explicit files and targets, context level, and no line reveal; they honor the byte budget and refuse unsupported or ambiguous boundaries. Wildcard `open` entries (`*#TARGET`) expand across every matching selected file (e.g. both `design.md#fn` and `code.py#fn`).

A host that gives the server to an agent it does not trust with other directories sets `SUB0CANVAS_WORKSPACE` and `SUB0CANVAS_WORKSPACE_LOCKED=1`: any other `workspaceRoot` is refused.

`canvas_batch` accepts either an ordered `ops` array or a bounded Python-subset `script`. Script reads observe prior edits in the same request. Script grep accepts literal patterns. Use the `ops` form for regular-expression searches. A script can issue 32 Canvas calls and return 128 KiB of log output. A failed script discards staged edits, claims and cursors. Successful section edits return a compact receipt by default. Set `returnFold` to `true` to include a view.

## Portable packages

The same server and skill can be staged for Antigravity, Claude Code, Codex or VS Code. The destination must be absent or empty; the packages need Python 3 and the native CLI, resolved via `SUB0CANVAS_EXE` or `PATH`.

```bash
python3 tools/stage-mcp-plugin.py antigravity /tmp/sub0canvas-antigravity
python3 tools/stage-mcp-plugin.py claude /tmp/sub0canvas-claude
python3 tools/stage-mcp-plugin.py codex /path/to/sub0canvas-marketplace
python3 tools/stage-mcp-plugin.py vscode /tmp/sub0canvas-vscode
SUB0CANVAS_EXE=/path/to/sub0canvas python3 tools/test_stage_mcp_plugin.py
```

### Codex local installation

Stage into a persistent directory, then register its absolute path with
`codex plugin marketplace add /path/to/sub0canvas-marketplace`. Restart the
desktop app, open Plugins, select **Sub0Canvas Local**, and install **Sub0Canvas**.
Keep the staged marketplace directory available for refreshes.
[Codex marketplace documentation](https://developers.openai.com/plugins/build/plugins#add-a-marketplace-from-the-cli)

Put Python 3 and the matching native `sub0canvas` CLI on the desktop host's
`PATH`, or supply an absolute `SUB0CANVAS_EXE` in the host environment for the
native binary. In a new chat, invoke the **sub0canvas-folding** skill, run
`canvas_info`, and call `canvas_fold` with the project’s absolute
`workspaceRoot` and an existing file. Pass `workspaceRoot` explicitly unless
`SUB0CANVAS_WORKSPACE` is set in the host environment. The server's working
directory is the installed plugin package.

The packages are tested by launching their server from a separate working directory. Host discovery and viewer rendering still require in-host testing. See the [portability brief](../docs/sessions/mcp-portability.md).
