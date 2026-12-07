# Briefs for follow-up sessions

A brief is a self-contained description of one piece of work that a fresh session (or a person) picks up without the conversation that produced it. Start a session with: "Read `docs/sessions/<file>.md` and do it."
The project's state is in [../RESUME.md](../RESUME.md) and [../BACKLOG.md](../BACKLOG.md); a brief is for one task (goal, what is left, done means), and it links to the evidence rather than holding it. A brief carries no progress log.

## The workflow

1. **Write** one when work is found that belongs in its own session. Copy the template below, name the file after the task (`kebab-case.md`), add it to *Open* below, and point the backlog item at it.
2. **Pick up**: work from it. Ask the owner where it is unclear rather than guessing.
3. **Close**: on close, move the evidence (numbers, decisions, what was left) to its design doc, RESUME or BACKLOG, then delete the brief in the same change. Git history and the tags keep it.

## Work packages and working notes

* A piece of work too large for one session is a folder: a `README.md` with the order, what each package needs, the model that suits it and the questions for the
  owner, and one brief per package (first: [agent-review/](agent-review/README.md)). Contracts the packages share live in a design doc, not in the briefs.
* The working notes AGENTS.md asks for are not a brief: a file named `<task>-notes.md` beside the briefs, holding the log. It is deleted at close, in the same change,
  after what survives has moved to RESUME, BACKLOG and the design docs.

## Template

```markdown
# Follow-up session: <task>

Backlog: <item>. Design: <BACKBONE.md section and slice>.

## Goal
<one paragraph: what to build or establish, and what not to do>

## Left
<the work, briefly, with links to the evidence>

## Done means
<the observable end state: which test passes, which doc says what, which measurement shows it>

## Environment and constraints
<toolchain, paths; the owner's standing rules (AGENTS.md)>
```

## Open

| Brief | Task |
|---|---|
| [write-tooling.md](write-tooling.md) | Virtual draft files, safe writes, cursor reads, ordered batches and Unix-style CLI operations |
| [viewer-consolidation.md](viewer-consolidation.md) | **First in the front door:** one Web viewer over one lazy backend contract; the Git browser page goes, folding and edits come to the shell |
| [canvas-front-door.md](canvas-front-door.md) | **Part of the next milestone, the Canvas backbone:** the viewer as the backbone of the portal view (the front door): shell, provider, follow, layer views, link health, deep links |
| [capture-and-lifetime.md](capture-and-lifetime.md) | Finish producer capture, general body reachability and Windows directory durability |
| [agent-review/](agent-review/README.md) | The agent takes part in a review round: review commands, git-ref log, `sub0canvas review` (four packages left) |
| [folding/](folding/README.md) | Remaining folding work: provider promotion, shared budgets and levels, volatile regions, scratch files and workspace edit bounds |
| [treesitter-language-rollout.md](treesitter-language-rollout.md) | **Next for outlining:** tree-sitter as the one outliner for every language, C++ first; the hand-written readers go |
| [outline-coverage-and-names.md](outline-coverage-and-names.md) | **Next for outlining (designed, owner 2026-12-07):** the C/C++ extension table, `tree`/`legacy`/`none` coverage flags and a gap report, a well-formed qualified-name conformance suite, the heap row and the consumer rung's Sub0Platform source; four independent tasks |
| [dependency-license-registry.md](dependency-license-registry.md) | Generate the dependency license registry, release notices and SPDX SBOM from CMake builds |
| [desktop-viewers.md](desktop-viewers.md) | Share the Git browse API and deliver native and scriptable Python viewers |
| [cpp-coverage-follow-up.md](cpp-coverage-follow-up.md) | Close current C++ review gaps and prove the planned backend contracts |
| [s0-scale-harness.md](s0-scale-harness.md) | S0: the sizes beyond 10^5 lines, profile B, change sets, the index against the truth |
| [v0-worktree-snapshot.md](v0-worktree-snapshot.md) | V0: Markdown blocks, Markdown rendered in the viewer, the worktree's uncommitted state, merge titles |
| [platform-migration.md](platform-migration.md) | Move Sub0Squad's platform layer to Sub0Platform, with the `getenv` fix; Squad and Canvas consume it |
| [canvas-runtime-evidence.md](canvas-runtime-evidence.md) | Receive on-demand trace evidence from Sub0Squad on the exact canvas revision that ran |
| [canvas-test-coverage.md](canvas-test-coverage.md) | Later U8: per-test coverage in source and scoped assertion evidence |
| [canvas-prose-verification.md](canvas-prose-verification.md) | Verify prose against the code and tests that support it, with revision-bound evidence |
| [canvas-source-addressing.md](canvas-source-addressing.md) | Shared source addressing for edits and diagnostics; viewpoint clones |
| [scale-extraction.md](scale-extraction.md) | One unbounded extraction: the local gold pipeline and the anonymised replicator (low priority) |
