# Follow-up session: one outliner, the last of the old readers

Backlog [Robust outlining](../BACKLOG.md#robust-outlining-one-outliner). Decided: [DECISIONS.md](../DECISIONS.md) 12. Design:
[BLOCK_DISCOVERY.md](../BLOCK_DISCOVERY.md) 4.5; what was measured on Python is in its 7.9 and 7.10.

## Goal

tree-sitter is the one way Canvas reads the structure of a file: one provider engine, with each language as data (its pinned grammar and a mapping from syntax
nodes to block kinds, names and spans). Every language with a provider is read this way ([BLOCK_DISCOVERY.md](../BLOCK_DISCOVERY.md) 4.5 and 4.9). The hand-written
line scanners that remain beside the providers (`scan.hpp`, the places that branch on "is it Python") go as their last user goes.

The owner decided **whether**. Measurements decide **the order, and what has to be fixed**; a language that falls short is improved, not given a second mechanism.

## Work left, in order

1. **The consumers of the old readers.** `isPythonPath` and `endsInsideBlock` are public and used by Sub0Squad (`contract.cpp`, `fork.cpp`,
   `canvas_agent.cpp`) and the mock squad: give them a replacement and move both consumers first. Squad's section ownership still picks symbols with
   `matchingFoldRegions` (move it to `symbolTargets`), and its `callAt` can become `usesOf`.
2. **Remove** `trackMultiline` (now used for the marker scan beside the tree and the Python damage cutter), `nameBefore`, `matchingFoldRegions` and the
   `bool python` overloads once step 1 has moved their users; add each removed name to `check_one_account` and [INTEGRATION.md](../INTEGRATION.md).
3. **More languages** as a use appears: PHP, Ruby, Lua, SQL, Dockerfile, diff, zsh.

   A new language is a provider and its extensions; a format that holds others lists `EmbeddedRegion`s and needs nothing else. JSON, YAML, TOML and XML
   are read for folding only and are not snapshot candidates. A templating grammar whose host text is split across a file, or a grammar that ships a useful `injections.scm`,
   is the case for running that query through the C query API (BLOCK_DISCOVERY.md 4.2, "What tree-sitter gives").
   Each new language sets `OutlineNode::separator`, adds its rows to the R-BLK-17 table (`test_folding.cpp`), and reads the identity migration report
   if it replaces another reader (R-BLK-10, [BLOCK_DISCOVERY.md](../BLOCK_DISCOVERY.md) 4.6). Data and markup need their own block kinds and a rule for which
   are worth showing, so a large file is not thousands of blocks.

## Limits met by content detection and embedded regions

* Only the outer provider's language is recorded per file; a region's language is in the provider name only.
* Markdown code examples are fold targets, not identity blocks. HTML inline `style=` and `on*=` attributes, template literals tagged with a language and
  Vue or Svelte files are not read as regions.
* Detection scans the whole of a `.c` or `.h` file (about 3.6 us per KiB, GCC 15 `-O2`, one run over 4,000 files) on each outline; cache by content id if a
  budget is missed.

## Watch

* **Speed.** Parse cost is recorded in [BLOCK_DISCOVERY.md](../BLOCK_DISCOVERY.md) 4.5 and 4.10; where a budget is missed, cache by content id, then reparse
  incrementally. `RevisionIndex` cold cost on large histories is the first place to look.
* **Size and build time** of each grammar; C++'s is far larger than Python's 484 KB. The WebAssembly reader does no outlining today; if it is to, set a size budget.
* **Consumers** prove their own use when they move their pin ([INTEGRATION.md](../INTEGRATION.md)); this repository does not build or test against them.

## Done means

Both consumers are off the old readers and those are removed; no hand-written reader of structure remains (the damage cutters apart); both CI runs are green.

## Needs the owner

* **Fetch grammar dependencies through CMake CPM.**
* **Grammar downloads are approved** (owner, 2026-12-03: "All listed grammars", then of HTML, JSON, YAML, XML and CSS: "Add them and extend the list as we
  should fully utilise what tree-splitter can provide our project (licenses permitting if the grammers may have independnet licenses)"): every grammar named in
  step 3, and any other tree-sitter grammar that serves this project. Fetch, pin to a release and build. **Each grammar has its own licence:**
  check it before use and ship its notice; ask the owner when it is not permissive, is unclear, or the grammar needs more than C or C++ sources to build.
* **A file whose language has no grammar** gets no code blocks (marker regions, line ranges and file folds still work).
