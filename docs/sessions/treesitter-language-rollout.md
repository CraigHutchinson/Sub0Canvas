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
1. **The engine.** Split `python_provider.cpp` into the shared walk, damage recovery and fold targets, and a language description. Decide there:
   * **one naming rule.** Preserve language-qualified names such as Python's `Engine.start` and C++'s `Engine::start`. Map both to the shared address grammar.
   * **a recovery hook per language family.** Recovery is Python-shaped (indent cuts, `def` and `class` prefixes, quote counting); C-like text needs cuts by
     brace depth. A small cutter per family, used only on damaged text, is allowed.
   * **what else is language data:** leading targets (`outline_targets.hpp`), marker comments (`markers.cpp`), where `SYMBOL` inserts in C++ (`canvas.cpp`),
     the skeleton's default language, shebang detection, and `closer`, which the Python provider never sets (`outline.cpp` then points one line past the body).
   * **cost:** measure the existing per-thread parser reuse and the worst case for damaged text. `BlockIndex` already skips parsing unchanged indexed content.
     Measure repeated folds and viewer reopens before adding a content-keyed cache. Include cold, warm and edited content and keep the memory cost visible.
2. **C and C++**, where the risk is: valid files with `#if` branches or macros can parse with errors, and `partial` refuses `SYMBOL` creation and holds
   identities. Treat preprocessor nodes as transparent, keep "has an error node" apart from "partial", and cover a function defined in both branches. Then
   conformance cases, the damage measurement of 7.10, and a comparison with `braces@5` over this family's repositories.
   Use the [corpus and Sub0Perf results](../BLOCK_DISCOVERY.md#45-tree-sitter-for-every-language) to make fixtures for the three remaining grammar cases
   and macro-decorated declarations. Verify bounded damage recovery, classify all unplaced identities and check attached items.
   The registered-provider trial requires the real golden re-capture in [backlog item 2](../BACKLOG.md), with the candidate in that
   producer build. Check cold discovery and indexing, edited content, and repeated views before changing the registry.
3. **The other languages**, in this order:
   * the brace languages in the registry: JavaScript, TypeScript (with TSX and JSX), C#, Java, Go, Rust; then Objective-C, Swift, Kotlin;
   * the project's own files: Markdown, JSON, YAML, Bash, PowerShell, TOML;
   * web and data: [HTML](#html-page-folding), CSS, XML;
   * further languages as a use appears: PHP, Ruby, Lua, SQL, Dockerfile, diff.

   Data and markup need their own block kinds (keys, objects, elements) and a rule for which are worth showing, so a large JSON file is not thousands of blocks.
4. **The readers beside the providers, and their consumers:** marker regions (comments from the tree), skeleton expansion, symbol edits, cut-reply checks.
   `isPythonPath` and `endsInsideBlock` are public and used by Sub0Squad (`contract.cpp`, `fork.cpp`, `canvas_agent.cpp`) and the mock squad: give them a
   replacement and move both consumers first.
   Consolidate symbol selection for reads, edits and Squad section ownership on the same exact-or-unique address resolver. Today they share
   the outline but still resolve names separately. Use qualified duplicate methods to prove that a reply stays with its intended section.
5. **Remove** `braces@5`, `markdown@1`, `trackMultiline`, `nameBefore` and the `bool python` overloads (the rest of `scan.hpp` is general and stays); add each
   removed name to `check_one_account` and [INTEGRATION.md](../INTEGRATION.md).

Each language is one change: grammar, mapping, conformance cases, identity fixtures and its numbers.

**Then declared and used names** (R-BLK-13 and 14; design in [BLOCK_DISCOVERY.md](../BLOCK_DISCOVERY.md) 4.5, reviewed; it needs C and C++ promoted first).
Make the engine's language description able to carry the queries for them from step 1, using each grammar's `tags.scm` where it is good enough.

## HTML page folding

The CLI can fold the whole file today. On `index.html`, `context` finds the inline
`mount` call through the fallback, and `index.html#body` does not resolve.

* **Markup:** Add the HTML grammar through CPM and use the shared Tree-sitter provider for `.html` and `.htm`. Prove that file-level context exposes
  the element hierarchy, that an element can be folded and revealed independently, and that folding it keeps sibling elements at their current detail.
  Cover nested elements, repeated tags and IDs, void elements, multiline tags, and an incomplete closing tag. Use `index.html` and `fold-lab.html` to
  exercise the shared CLI, SDK and viewer folding behavior. Include a large page in the cold, warm and edited-content rollout measurements.
* **Embedded languages (D4):** Use `vscode-canvas-proof.html` to prove that inline JavaScript and CSS can fold inside their owning `script` or `style`
  element. Keep their ranges in page coordinates and preserve the element hierarchy. Cover external script tags and data scripts so the provider only parses
  an embedded body with the grammar for its content. See [BLOCK_DISCOVERY.md](../BLOCK_DISCOVERY.md#48-one-file-several-languages-and-discovery-that-arrives-in-pieces-owner-2026-12-01-design-only-nothing-built).

## Watch

* **Speed.** A full parse was 25 to 65 times slower than the line scan on Python (7.9). Measure full-view and index latency on large files and histories before
  C++ switches; reuse parses (cache by content id, then incremental reparsing) where a budget is missed.
* **Size and build time** of each grammar; C++'s is far larger than Python's 484 KB. The WebAssembly reader does no outlining today; if it is to, set a size budget.
* **Consumers:** run Sub0Squad's tests at each switch.

## Done means

No hand-written provider remains (the damage cutters of step 1 apart); every registered language goes through tree-sitter with conformance cases and recorded numbers; both CI runs are green.

## Needs the owner

* **Fetch grammar dependencies through CMake CPM.**
* **Grammar downloads are approved** (owner, 2026-12-03: "All listed grammars", then of HTML, JSON, YAML, XML and CSS: "Add them and extend the list as we
  should fully utilise what tree-splitter can provide our project (licenses permitting if the grammers may have independnet licenses)"): every grammar named in
  step 3 and the work above, and any other tree-sitter grammar that serves this project. Fetch, pin to a release and build. **Each grammar has its own licence:**
  check it before use and ship its notice; ask the owner when it is not permissive, is unclear, or the grammar needs more than C or C++ sources to build.
* **A file whose language has no grammar** gets no code blocks (marker regions, line ranges and file folds still work), so `braces@5` can go. This is the
  default taken until the owner says otherwise. Today `braces@5` is also the fallback for every other extension: those files lose
  their blocks unless step 3 gives them a grammar, so it does that before step 5.
