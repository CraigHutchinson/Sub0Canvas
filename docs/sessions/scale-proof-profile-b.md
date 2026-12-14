# Follow-up session: prove Canvas on profile B with one real work item

Backlog: none yet (point it from the scale items when picked up). Design: [SCALE.md](../SCALE.md) section 2 (profile B) and section 7 (rung S3-private); agent evidence: the MCP shootout in Sub0Squad's `docs/proving/shootout/README.md`.

## Goal

Show, on the owner's private monorepo (profile B: about 440,000 tracked files, mostly not code), that an agent doing **one real, landed work item** through the Canvas MCP server and CLI reads a bounded amount of text, spends fewer tokens than the same agent with ordinary file tools, and reaches the same result. The claim to test is the shootout's: Canvas pays off when the code is larger than the agent's window. The shootout's S2 fixture is about 160 lines; its first Claude Haiku 5.5 pairs gave -14% input and -63% uncached input with the `targeted-text` profile and **+49% input** with the neutral prompt, so a profile B result can go either way and the neutral arm is part of the proof. Do not publish a name, path, title, tracker key or link of the source (R-CHG-9); rounded counts and ratios only.

## Left

1. **Model-free scale pass (P0).** On a scratch clone of profile B, never the owner's working checkout, measure through the real MCP server and the CLI: cold and warm `fold` of a directory at about 10^2, 10^3, 10^4 and 10^5 code files, output bytes, peak memory, `grep` and `ls` over the whole tree, a `canvas_edit_section` on a file in a very large directory, and the kinds pass over a tree where two thirds of the files are not code. An early probe on one machine (cold, one run each, not a measurement) folded a 4,400-code-file subtree in 3.5 s and a 12,600-code-file subtree in 4.3 s, each to a few KB of output; the C and C++ cold parse on large histories is the known risk ([RESUME.md](../RESUME.md)). Record against the budgets in [SCALE.md](../SCALE.md) section 6.
2. **Pick the work item.** A landed change, so the answer is known: 5 to 30 files across at least three directories, C++ and C# both touched, a description a person could write as an issue, and not trivially a rename. The starting state is its parent commit in the scratch clone. The oracle is model-free: the landed diff's file set, per-hunk equivalence with a stated tolerance, and a build or test step only if it is cheap. Write the scorer before any model run, as `tools/agent-smoke` does for review rounds.
3. **Paired model trials (P2).** Haiku 5.5, low effort, same prompt and start bytes, at least five pairs per profile, `neutral` and `targeted-text`. At this size Control **must** have search (`Grep`, `Glob`), or it cannot navigate and the comparison is void; Canvas has only the MCP tools. Record the shootout's measures (input including cache, uncached input, output, requests, peak request, tool failures, wall time, cost) and the oracle's verdict. Report a failed or partial result as one; a pair counts only if its harness ran clean (the first Haiku pair was void because the CLI could not start under the MCP child's `PATH`).
4. **Publish** the anonymised table in SCALE.md section 6 and the shootout doc; keep raw streams local.

## Done means

- P0 numbers are in SCALE.md section 6, rounded, next to the budget each one meets or misses, with the misses listed in BACKLOG.
- The work item, its oracle and its scorer are described by shape only, and the scorer self-tests without a model.
- At least five clean pairs per profile have a verdict and the shootout's table; the write-up says whether Canvas beat Control at this scale and by how much, with noise.
- Nothing that identifies the source is in the repository, a commit message or a post (the pre-push gate's private-name check passes).

## Environment and constraints

- **Decide before P2 (owner):** the model arm sends profile B source to a hosted model API, and [AGENTS.md](../../AGENTS.md) says closed-source code is never uploaded. P0 and the scorer are local. If the owner does not clear P2 for hosted models, run it with the local runtime on port 8092 (the shootout's queued local-model rows) and say so in the table.
- Windows: MSYS2 UCRT64 first on `PATH`, for the build and for the MCP server's child process (the CLI exits `0xC0000139` without it).
- Run the shootout runner `claude_ledger_shootout.py` as the template for command, isolation and telemetry; a profile B runner shares its provenance record and differs in fixture and scorer.
- A scale pass is a local timing run: quiet machine, mains power, never in CI.
