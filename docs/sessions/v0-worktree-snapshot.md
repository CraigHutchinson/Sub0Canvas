# Follow-up session: V0, Markdown in the viewer (what is left)

Backlog: item 8. Design: [AUTHORING.md](../AUTHORING.md) sections 3, 4 and 7 (V0); [BLOCK_DISCOVERY.md](../BLOCK_DISCOVERY.md) 4.4 (Markdown); requirements R-AUTH-1, R-AUTH-11, R-BLK-9 in [REQUIREMENTS.md](../REQUIREMENTS.md).

## Goal

Open this repository's own docs in the viewer as a layered document. `sub0canvas snapshot <dir> [paths...]` (in `app/`) and `tools/serve.mjs` already write and serve a `layered-doc-1` snapshot of a git repository's history for a pathspec. The uncommitted state (`--worktree`) and merge titles are built; what is left is Markdown.

## Left

1. **A hand-checked Markdown corpus** (`fixtures/languages/markdown/`) with the R-BLK-1, 3, 4 checks. The provider is built (`treesitter-markdown@2`): ATX and Setext headings as nested sections, fenced code blocks as fold targets whose content is read in their own language, quoted and listed headings left as text.
2. **The viewer renders `.md`** (a small renderer in `src/`, no dependency) with sections as blocks (select, fold, history); code unchanged; `npm test` cases for the renderer and for a Markdown snapshot.
3. A screenshot of the docs in the viewer under `docs/screenshots/`; AUTHORING.md and REQUIREMENTS.md say what is built.

## Done means

* `sub0canvas snapshot . docs` writes a snapshot that the viewer opens: every heading of every doc is a block, Markdown renders, code still renders; a golden snapshot of a small fixture tree is byte-compared.
* `ctest --preset quick` and `npm test` are green; the viewer still opens the demo and the mock attempts read-only from `file://` (R-AUTH-11).

## Environment and constraints

[AGENTS.md](../../AGENTS.md): C++23, MinGW-w64 UCRT GCC and Ninja on Windows; the viewer has no dependencies and runs as classic scripts. No downloads.
