# MCP portability working notes

## Live smoke

A single paired smoke used `gpt-5.6-luna` through this session's agent runner, with independent temporary workspaces, one ordinary-file control and one MCP tool arm. Both received the same task: implement `total_order(items, discount=0)`, reject negative prices and discounts outside 0–100, and return the discounted sum including zero for empty input. The MCP arm used `canvas_fold`, `canvas_zoom`, and `canvas_edit_section` against the modified server and locally built CLI. An independent verifier passed six checks per arm, including a generator and invalid inputs. The runner did not provide comparable usage or token counts; one tiny task and one run per arm cannot establish efficiency or general model compatibility. The larger Sub0Squad S1/S2 results use a different runner and older server and are not comparable.

## Open findings

- Codex resolves a bundled stdio server’s relative working directory from the installed package. Callers supply the absolute workspace root or set `SUB0CANVAS_WORKSPACE`. Desktop marketplace discovery and tool smoke still need in-host verification. [Codex launch resolution](https://github.com/openai/codex/discussions/28145)

- Claim identities still compare target strings; aliases and parent/child spans can overlap without conflict. Move resolution and conflict decisions to native canonical identities before treating these claims as hard ownership.
- The worktree publisher coordinates cooperating MCP writers only; uncooperative external writers can race the final check and rename. A multi-file atomic generation and crash recovery require the transaction design in [write tooling](write-tooling.md).
- MCP app metadata is still Antigravity-specific in the staged packages. Version negotiation advertises the tested 2024-11-05 revision; newer revisions need their own conformance tests. The VS Code MCP provider and copied server have passed package and mock tests, but not in-host discovery or viewer checks. Implement and prove the host-neutral boundary in [MCP portability](mcp-portability.md).
- Native whole-line certification currently covers Markdown headings and eligible C/C++ functions; Python definitions use Python's AST. Unsupported targets, files larger than 256 KiB, and binaries lacking the new structured field fail closed.
