# Follow-up session: one outliner, tree-sitter for every language

Backlog [Robust outlining](../BACKLOG.md#robust-outlining-one-outliner). Decided: [DECISIONS.md](../DECISIONS.md) 12. Design:
[BLOCK_DISCOVERY.md](../BLOCK_DISCOVERY.md) 4.5; what was measured on Python is in its 7.9 and 7.10.

## Goal

tree-sitter is the one way Canvas reads the structure of a file: one provider engine, with each language as data (its pinned grammar and a mapping from syntax
nodes to block kinds, names and spans). The hand-written readers (`braces@5` and its fold targets, `markdown@1`, the line scanners of `scan.hpp`, the places
that branch on "is it Python") are removed as their last user goes. Python is done.

The owner decided **whether**. Measurements decide **the order, and what has to be fixed** before a language switches; a language that falls short is improved,
not left on a second mechanism.

## Work, in order

0. **Use the identity migration gate** (R-BLK-10, [BLOCK_DISCOVERY.md](../BLOCK_DISCOVERY.md) 4.6). Read the per-file reconciliation report
   for each provider switch and account for the carried, added and unplaced identities before adopting it.
1. **The engine.** The shared walk, parser reuse and retained parse are in `treesitter_engine.hpp`; each language is a projection with its recovery, and its
   leading comment and import runs are a `LeadingSyntax` value. Still to make language data:
   * **one naming rule.** Python writes `Engine.start`, C++ `io::Reader::start`; map both to the shared address grammar.
   * marker comments (`markers.cpp`), where `SYMBOL` inserts in C++ (`canvas.cpp`), the skeleton's default language, shebang detection, and `closer`,
     which the Python provider never sets (`outline.cpp` then points one line past the body).
   * **cost:** measure repeated folds and viewer reopens before adding a content-keyed cache; incremental reparsing after an edit is not built.
2. **C and C++.** Registered by default on 2026-12-07, `.h` read as C++; the provider, its conformance cases, the damage measurement, the identity
   migration gate and what the switch moved are in [BLOCK_DISCOVERY.md](../BLOCK_DISCOVERY.md) 4.5. Left: watch the
   cold cost (BLOCK_DISCOVERY.md 4.5, "Cost") on large histories; reuse parses where a budget is missed.
   Smaller: `qualifiedName` in `c_family_provider.cpp` asks each node for its parent repeatedly, quadratic in nesting depth per block; several
   `TEST(Suite, Name)` blocks in one file are all named `TEST`, as under `braces@5`, so the address needs ordinals or the macro's arguments.
3. **The other languages**, in this order:
   * the brace languages still on `braces@5`: TypeScript (with TSX), C#, Java, Go, Rust; then Objective-C, Swift, Kotlin;
   * the project's own files: YAML, Bash, PowerShell, TOML;
   * XML;
   * further languages as a use appears: PHP, Ruby, Lua, SQL, Dockerfile, diff.

   A new language is a provider and its extensions; a format that holds others lists `EmbeddedRegion`s and needs nothing else. JSON is read for folding
   only and is not a snapshot candidate. A templating grammar whose host text is split across a file, or a grammar that ships a useful `injections.scm`,
   is the case for running that query through the C query API (BLOCK_DISCOVERY.md 4.2, "What tree-sitter gives").

   Data and markup need their own block kinds (keys, objects, elements) and a rule for which are worth showing, so a large JSON file is not thousands of blocks.
4. **The readers beside the providers, and their consumers:** marker regions (comments from the tree), skeleton expansion, symbol edits, cut-reply checks.
   `isPythonPath` and `endsInsideBlock` are public and used by Sub0Squad (`contract.cpp`, `fork.cpp`, `canvas_agent.cpp`) and the mock squad: give them a
   replacement and move both consumers first.
   Consolidate symbol selection for reads, edits and Squad section ownership on the same exact-or-unique address resolver. Today they share
   the outline but still resolve names separately. Use qualified duplicate methods to prove that a reply stays with its intended section.
5. **Remove** `braces@5`, `trackMultiline`, `nameBefore` and the `bool python` overloads (the rest of `scan.hpp` is general and stays); add each
   removed name to `check_one_account` and [INTEGRATION.md](../INTEGRATION.md). `braces@5` serves `.cs`, `.java`, `.ts`, `.tsx`, `.go`, `.rs`, `.m`, `.mm`, `.swift` and `.kt`, its fold
   targets (`braceTargets`) serve the same files, and the `C++ outliner` benchmark rows compare against it.

Each language is one change: grammar, mapping, conformance cases, identity fixtures and its numbers.

**Then declared and used names** (R-BLK-13 and 14; design in [BLOCK_DISCOVERY.md](../BLOCK_DISCOVERY.md) 4.5, reviewed; it needs C and C++ promoted first).
Make the engine's language description able to carry the queries for them from step 1, using each grammar's `tags.scm` where it is good enough.

## Limits met by content detection and embedded regions

* An edit that moves a file to another language is reconciled by the ordinary edit rules, so a block the new grammar does not see is retired rather than
  held unplaced (`block_index.cpp`, the line pairing runs only on unchanged text). Running the provider migration on the old text first would compose
  the two tested paths.
* Only the outer provider's language is recorded per file; a region's language is in the provider name only.
* Markdown code examples are fold targets, not identity blocks. HTML inline `style=` and `on*=` attributes, template literals tagged with a language and
  Vue or Svelte files are not read as regions.
* Detection scans the whole of a `.c` or `.h` file (about 3.6 us per KiB, GCC 15 `-O2`, one run over 4,000 files) on each outline; cache by content id if a
  budget is missed.

## Watch

* **Speed.** A full parse was 25 to 65 times slower than the line scan on Python (7.9). Measure full-view and index latency on large files and histories before
  C++ switches; reuse parses (cache by content id, then incremental reparsing) where a budget is missed.
* **Size and build time** of each grammar; C++'s is far larger than Python's 484 KB. The WebAssembly reader does no outlining today; if it is to, set a size budget.
* **Consumers** prove their own use when they move their pin ([INTEGRATION.md](../INTEGRATION.md)); this repository does not build or test against them.

## Done means

No hand-written provider remains (the damage cutters of step 1 apart); every registered language goes through tree-sitter with conformance cases and recorded numbers; both CI runs are green.

## Needs the owner

* **Fetch grammar dependencies through CMake CPM.**
* **Grammar downloads are approved** (owner, 2026-12-03: "All listed grammars", then of HTML, JSON, YAML, XML and CSS: "Add them and extend the list as we
  should fully utilise what tree-splitter can provide our project (licenses permitting if the grammers may have independnet licenses)"): every grammar named in
  step 3 and the work above, and any other tree-sitter grammar that serves this project. Fetch, pin to a release and build. **Each grammar has its own licence:**
  check it before use and ship its notice; ask the owner when it is not permissive, is unclear, or the grammar needs more than C or C++ sources to build.
* **A file whose language has no grammar** gets no code blocks (marker regions, line ranges and file folds still work).
