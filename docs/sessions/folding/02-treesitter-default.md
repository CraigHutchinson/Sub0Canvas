# Follow-up session: tree-sitter becomes the Python outliner

Backlog: "Robust outlining" in [BACKLOG.md](../../BACKLOG.md). Design and measurements: [BLOCK_DISCOVERY.md](../../BLOCK_DISCOVERY.md) 7.10. Decided:
[DECISIONS.md](../../DECISIONS.md) 12.

## Goal

`treesitter-python` is what every caller gets for Python, and `indent@3` is gone. tree-sitter stays inside the canvas: linked privately, no tree-sitter type or
header in a public one, nothing for Sub0Squad to declare or call. C++ stays on `braces` (unmeasured with tree-sitter).

## Left

In order:

1. **One meaning for `partial`.** The provider sets it on any syntax error; `outline.cpp` and `claims.cpp` read it as "region markers unbalanced" and would warn on,
   or refuse, every half-written edit. Give marker damage its own flag first (test: a claimed edit that leaves Python half-written is accepted).
2. **Parity:** the leading comment and import fold targets `indent@3` gives; list and accept the span changes of 7.10 (identity records and fixtures change: one
   deliberate batch, DECISIONS.md section 1).
3. **A module** in `cmake/modules.cmake`, so area gates and the closure checks see it, and the option goes: consumers get it. It is the one C dependency of the
   library; keep `protocol/`-style separation if the module rules need it. Ship the two MIT notices.
4. **One choice of provider:** replace the three direct `indentProvider()` calls in `outline.cpp` and every `bool python` that only picks a provider.
5. **Remove the old:** `IndentProvider`, `indentTargets`, `indentProvider()` (add to `check_one_account`, list as breaking in [INTEGRATION.md](../../INTEGRATION.md)).
   The new provider itself falls back to `indent@3` for damaged text over 256 KiB and for a piece it cannot read: replace that with its own indent rule
   (`lastUnder` is already there) and re-measure.
6. **Stale text:** the parts of BLOCK_DISCOVERY.md 7 that propose our own lexical layer (slices L1 to L8) and the backlog's wording for them; `indent@3` in
   MODULES, REQUIREMENTS, FOLDING and README tables.
7. **Consumers:** Sub0Squad answers reads through the canvas (`answerRead`) and `fork.cpp` matches symbols with `matchingFoldRegions` (checked at Squad
   `b9c9d52`), so the default reaches them with no change of theirs. Check that once the provider is swapped.

## Done means

`test_blocks` and `test_folding` pass with the new provider as default; no `indent@` name remains outside history and decisions; the damaged-file measurement is at
least what 7.10 records; both CI runs are green (Sub0Squad's build then fetches and compiles the C sources through the canvas, with no change of its own).

## Environment and constraints

Not checked yet: MSVC, WebAssembly, memory use, incremental reparsing, damage in more than one place. A fork or an upstream report needs the owner (their rules
forbid a coding agent opening issues or pull requests); none is needed so far.
