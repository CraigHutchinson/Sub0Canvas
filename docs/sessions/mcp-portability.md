# Follow-up session: portable Sub0Canvas MCP tools

Backlog: item 25. Provisional design. Operation contracts belong in [write tooling](write-tooling.md), [source addressing](canvas-source-addressing.md), and the [workspace folding surface](folding/08-workspace-surface.md).

## Goal

Run the same Sub0Canvas tools through Antigravity, VS Code, Claude Code and Codex. Each host installs its own package, with independently verifiable launch configuration and the same tool behavior. Establish which tasks models perform accurately with the tools through a reproducible comparison.

## Left

1. Keep outline spans, canonical block identities, fold budgets and edit semantics with the native Canvas CLI and application boundary. Extend structured targeting and prove transaction behavior before distributing writes to more hosts. MCP owns stdio JSON-RPC, protocol negotiation, tool schemas, request mapping and responses. Keep one source for that runtime, the standard MCP App resource and the agent skill. Select Antigravity’s pane and sidebar metadata in its host adapter. Preserve text tool results for clients that use tools without rendering the app.
2. Stage each package from an explicit list of shared files and host entry points. Run the bundled server from inside the installed package. Resolve the native CLI via `SUB0CANVAS_EXE` or `PATH`, with local build discovery for source development. Antigravity uses `mcp_config.json` and `${PLUGIN_ROOT}`. VS Code extends its VSIX with an MCP server definition provider while retaining its editor commands. Claude Code uses `.claude-plugin/plugin.json` and a root `.mcp.json` with `${CLAUDE_PLUGIN_ROOT}`. The Codex local marketplace and installation steps are documented with the [portable packages](../../antigravity/README.md#codex-local-installation). [Antigravity plugin guide](https://antigravity.google/docs/build-plugins/) · [VS Code extension guide](https://code.visualstudio.com/api/extension-guides/ai/mcp) · [Claude Code plugin reference](https://code.claude.com/docs/en/plugins/manifest-reference)
3. Build the deterministic shootout from Canvas-owned fixtures, prompts and verifiers. Record the fixture seed or revision, prompt and harness revisions, model and runner versions, MCP server and CLI revisions, settings, and trial count. Compare paired control and Canvas trials with the same model, task and starting bytes. Record exact edit success and unrelated-byte preservation, incorrect targets, refusals, retries, wall time and reported usage. Record unavailable usage explicitly. Publish deterministic protocol replay and live model results with their own provenance. [Agent smoke and testing tiers](../TESTING.md#the-agent-smoke)
4. Keep the shared runtime in Sub0Canvas until a second independently maintained product demonstrates a need for the same transport or packaging mechanics. Separate host packages prove portability of the Canvas tools. Consider cross-repository extraction when both products can run unchanged conformance fixtures against the proposed common interface and have an owner for its versioning and releases. [Module boundaries](../MODULES.md)

## Done means

- Each staged package starts the bundled MCP server from an unrelated working directory using the installed files. The same tests exercise `initialize`, `tools/list`, tool calls and errors on identical fixtures through each launch definition. Verify supported version negotiation, the same schemas and results across hosts, and the Antigravity metadata and standard viewer resource where applicable. [MCP lifecycle](https://modelcontextprotocol.io/specification/2025-11-25/basic/lifecycle)
- Smoke each available host for server discovery, `canvas_info` and a folded read. Record the host version and verify viewer rendering separately where supported. State which host or UI checks remain unverified.
- One command reproduces the model-free suite from a Canvas checkout. The live harness can run the smallest available model against the pinned server and CLI, with the paired control and verification captured in the run record.

## Environment and constraints

Follow [AGENTS.md](../../AGENTS.md). Use generated public fixtures and temporary workspaces, with no consumer checkout required. Keep package assembly separate from publishing.
