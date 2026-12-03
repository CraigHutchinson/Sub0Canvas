# Block discovery: finding the blocks of any language

Status: **D0 built** (2026-11-23: the seam, `braces@3` and `indent@2`, the block-comment, name and decorator fixes; `braces@4`, one-line definitions, 2026-12-01); D1-D3 are design (2026-11-25). Section 2 is the limits measured against v0.2.1, and
section 2.1 says what D0 changed and what is left. Sections 4.3 to 4.6 (declarative and data providers, tree-sitter, the snapshot record) are not built. It answers the owner's note that folding needs language-aware
processing (YAML, XML, JSON, Rust, Python, C++, JavaScript, TypeScript and more), that Notepad++ has an extensible mechanism, and that existing tools
should be drawn on rather than reinvented. It extends [BACKBONE.md](BACKBONE.md) (section 14, amendment A8) and [SCALE.md](SCALE.md) (section 4, "block discovery") and
states its requirements in [REQUIREMENTS.md](REQUIREMENTS.md) (R-BLK).

## 1. Why it matters more than folding

The same function, `foldRegions`, decides three things: what a folded view hides (CANVAS.md), what `SYMBOL name` addresses (the canvas), and **what a
block is**, so what carries an identity (LAYERED_DOCUMENT.md). A wrong fold is cosmetic. A wrong block is not: identities attach to it, layers anchor to
it, and every later use case (history, PR comments, an editor's margin) inherits it. Discovery is the foundation of the foundation.

The fold-target projection adds named containers and leading boilerplate through the existing language registry. The base block projection
continues to supply identities and replay spans. The provider options and verification are described in [Folding](FOLDING.md#3-what-the-outline-providers-can-supply).

## 2. Today's limits, measured

`foldRegions(text, bool python, bool all)` is a line heuristic: braces for C-like text, `def` and indentation for Python. The language is a `bool`,
chosen by `isPythonPath` (a `.py` suffix), and threaded through five call sites (`outline.cpp`, `canvas.cpp`, `layer_text.cpp` and `block_index.cpp`, the public
API). A probe against the v0.2.1 library (2026-11-18, `foldRegions(text, python, true)`) gave:

| input | found | what is wrong |
|---|---|---|
| C++ functions (the baseline) | `f`, `g` | right |
| Rust `fn first(x: &'a str) {` | `first` | right, by luck: the `'` of a lifetime opens a "character literal" that a second `'` happens to close |
| Rust `fn parse<T>(s: &str) -> T {` | a block with **no name** | the name is read as the identifier just before `(`, and `<T>` stops it |
| TypeScript `function id<T>(x: T): T {` | **no name** | the same |
| JavaScript `const add = (a, b) => {` | **no name** | the name is before `=`, not before `(` |
| Go `func (p *Parser) Term() float64 {` | named **`func`** | the receiver's `(` comes first |
| a `{` inside a `/* ... */` comment, then two functions | **no blocks at all** | block comments are not tracked, so depth never returns to zero |
| a C++ raw string holding `{` over several lines | `f` | right, by luck (the `"` and `)` balance) |
| Python `@staticmethod` then `def term` | `term`, from the `def` line | the decorator is left outside its block |
| YAML, JSON | nothing | data formats have no `(`, so nothing is function-like |
| (by reading the code) Python classes, nested functions, C++ classes and namespaces | not blocks | by design today: only outermost functions are blocks |

### 2.1 As built (D0, 2026-11-23)

Built: `lib/include/sub0canvas/blocks.hpp`, `lib/src/blocks.cpp` (`OutlineNode`, `Outline`, `OutlineProvider`, `Languages` with detection by file name, extension, then the `#!` interpreter; the providers `braces` and `indent`; `defaultLanguages()`),
`lib/src/scan.hpp` (shared line helpers), `foldRegionsOf` and `foldRegionsFor(path, ...)` in `outline.hpp`, `lib/tests/test_folding.cpp` and `test_blocks.cpp`. `foldRegions(text, python, all)` is a wrapper over the seam (Sub0Squad's calls build unchanged); canvas SYMBOL, the block index
and test localisation pass a path.

**The seam was byte-identical.** A dump of `foldRegions` (both `all` values), `sectionView` and `foldedView` over every source, doc and fixture file of the repository (about 3 MB) was unchanged against the previous library; `test_golden_replay`, the mock fixtures,
the viewer outputs and the benchmark metrics were untouched. The faults, one commit each, every case written first and seen failing:

| fault | provider | what changed |
|---|---|---|
| a brace or signature inside `/* */` (R-BLK-5) | `braces@2` | block comments blanked before the scan, across lines. The section 2 probe (a `{` in a comment, then two functions) did **not** reproduce: depth is relative, so a stray `{` before a function is tolerated. The fault that does reproduce is a `{` or `}` inside a comment within a function: the function never closes, so it and every later function vanish (four such cases failed before the fix). No file of the repository had it, so no output changed |
| names (R-BLK-4) | `braces@3` | generics (Rust, TypeScript), functions bound to a name (arrow functions, function expressions, typed bindings, assigned C++ lambdas), Go receivers (`Parser::Term`, so a method and a free function of one name stay two blocks) and Go type parameters, C++ `operator<` and friends. Over the repository the only output changes are about 19 distinct blocks that had an empty name and now have one; no block appears or disappears, no span moves |
| decorators (R-BLK-6) | `indent@2` | the `@name` lines directly above a `def` are inside the node (`first`); `FoldRegion::first` stays the signature line (views and SYMBOL unchanged) and `spanFirst` is the whole span, which the block index uses. No Python file of the repository carries a decorator, so no output changed |
| a definition whose line holds no `;` (R-BLK-3, 2026-12-01) | `braces@4` | a function on one line was a block only if the line held a `;`, so `function none() {}`, `void f() {}`, `fn none() {}` and `func None() {}` were no block: not listed, not addressable by name, no identity. Python (`def f(): pass`) was already right. A line is now also a definition when what lies between its parameter list and a brace pair that ends it reads as a function header (qualifiers, a return type, `throws`, an arrow); the body's content does not matter. The same holds for a `{}` or `{ ... }` alone on the line under its signature. A line that was a block before still is. A property bound to a function (`onClose: () => {`) is now named `onClose`, not `onClose:`. The fix is in the outline, not the fold policy: these blocks have nothing to hide, so `foldRegions` without `all` and the folded views do not select them. Over the C-like, JavaScript and Python sources of this repository, Sub0Platform and simdjson (old against new, same files) 6 blocks appear, all functions with empty bodies, and none disappears. A one-line constructor with a member initialiser list and no `;` is left out for now ([DECISIONS.md](DECISIONS.md) section 9) |

**Cost, and the lesson.** The first pre-push performance gate blocked the push: against the committed baseline the D0 commits made `foldRegions C++ 1e5 lines` +90%, Python +15% and `index cold build 1e5 lines` +12.5% (an interleaved `compare` against the build before D0 reproduced it). The
cost was in how the seam was written, not in what it computes: whole-vector copies and a character walk in the block-comment pass, a `std::string` copy and an `istringstream` split per text, a `std::string` per character of a signature line. The fix was one change: the providers read
`string_view` lines (`scan::splitViews`, one `memchr` per line), the comment pass runs only on a text that contains `/*` and works on one copy of the buffer with every offset kept, the name helpers take views and the fold regions take names by move. Output stayed byte-identical (9.2 MB, the repository
and two sibling sources); against the build before D0 C++ is -34% and Python -57%. What the correctness fixes still cost is **not measured**: the generated corpus has no `/*`, so the blanking copy is never paid there (a text with a block comment pays one extra copy and one linear pass). A probe of
that case belongs in the next benchmark revision.

**Left (D0's faults and gaps):** a one-line definition whose header the rule does not read is still no block unless its line holds a `;` (a Rust `where` clause with two bounds, a literal union return type, a constructor with a member initialiser list); a constructor whose member initialiser list is on its own line above a multi-line body is named after a member; `answerRead` for a SYMBOL in a brace language reads one line past the closing line; a Rust lifetime on a signature line (`fn f<'a>(x: &'a str) {`) opens a "character literal" that never closes, so that function is not found; CRLF text keeps a `
` on every line, which defeats the Allman rule (a signature line followed by a lone `{`);
multi-line decorators and the doc comments and attributes of C-like text are not yet inside the span; nested functions and classes are not nodes (outlines are flat); unnamed nodes still carry an identity (skipping them is an identity-policy change: check it against the golden replay first);
R-BLK-4 is asserted for the probe cases, not for arbitrary text; `index.outliners` is not in the snapshot (it is additive, R-FMT-2, but changes `layeredJson` and so every snapshot fixture and the exact byte metrics: one reviewed batch with the format change).

A block with no name breaks two rules at once: identity's second rule (same name, new signature) and `SYMBOL name` editing. A file whose blocks
vanish orphans every item anchored to it. These are the failure modes the design below must make impossible to ship unnoticed (section 6).

### 2.2 Language registration in Git replay

The default registry names the existing brace languages and selects the indentation provider for Python, including recognised shebangs. Markdown
files use `markdown@1` for ATX headings. Sections run up to the next heading and fenced examples do not introduce headings. Setext headings
and nested Markdown sections are follow-up work. Snapshots use the registry's path detection before fetching candidates. A scoped history
read can also recognise a shebang after fetching the text.

A native client can copy `defaultLanguages()`, register an `OutlineProvider` and its detection rules, then pass the registry to `BlockIndex` or
`RevisionIndex::Options::languages`. Finish registration before replay and keep the registry fixed while any index uses it. A new provider
version can change spans and identities, so replay from source when switching versions. The block index takes spans from the outline and
indexes each child as a separate block. A line lookup prefers the smallest containing span. The native, JSON and binary projections all read
the resulting index and need no language-specific decoding.

## 3. Prior art

Listed from knowledge, not from a fresh search; versions and licences are to be confirmed before anything is adopted (the owner approves every
download, AGENTS.md).

| system | how it finds structure | what to borrow | limits for us |
|---|---|---|---|
| **Notepad++** (Scintilla editor, Lexilla lexers) | a lexer per language (about 100, C++) styles the text and sets a **fold level per line** (a depth number plus a "header" flag on the line that opens a fold); **User Defined Languages**: an XML file declares comment and string delimiters, keywords, and fold open/middle/close keywords, for any language without code; external lexers as plugins through one interface | the fold-level-per-line representation (cheap, incremental, any language); a **declarative definition** for the long tail; one interface every lexer implements | fold levels give ranges, not names or kinds; written for highlighting, so a lexer's view of "a block" is whatever folds |
| **KDE KSyntaxHighlighting** (Kate, KWrite) | XML syntax definitions for about 300 languages; rules carry `beginRegion` / `endRegion` attributes that define folds; indentation folding as a per-language switch | a large, maintained, permissively licensed **data set** of language definitions with fold regions, readable without the Qt library | regions, not symbols; reading the XML means implementing its rule engine |
| **tree-sitter** | a generated, error-tolerant, incremental parser per language (C runtime, no dependencies; grammars for well over 100 languages); **queries** over the tree: `folds.scm` (Neovim, Helix), `outline.scm` (Zed: items and their names), `tags.scm` (definitions and their names; GitHub's code navigation), `locals.scm`, and **injections** (JavaScript inside HTML, a fenced block inside Markdown) | real syntax trees with **names, kinds and nesting**; error recovery (a half-written file still has blocks); incremental reparsing (an editor, scale); the upstream `tags.scm` / `outline.scm` queries, so we write no grammar and few queries | each grammar is generated C, some large (C++), so build time and binary size grow per language; a dependency to approve; licences per grammar (mostly MIT); trees can change between grammar versions, which moves block spans |
| **Language Server Protocol** | `textDocument/foldingRange` (ranges, kind: comment, imports, region) and `textDocument/documentSymbol` (a tree of symbols: name, detail, **kind** from a fixed list of 26, `range` for the whole and `selectionRange` for the name) | the **vocabulary**: symbol kinds, and the split between a block's whole span and its name's span; an LSP-fed outline for consumers that already run a language server (E1) | needs a running server per language: a process and I/O, so never in the pure core |
| **VS Code** | without a language extension: **indentation folding**, plus `folding.markers` (start/end regexes, such as `#region`) and `offSide` (a block ends before trailing blank lines, Python-style) in a language configuration; with one: folding and symbol providers | the **fallback chain**: a real outline when available, else markers, else indentation; markers as a cheap way to name regions | regex markers find regions, not functions |
| **TextMate grammars** (VS Code, GitHub, Shiki) | regex tokenisers with `foldingStartMarker` / `foldingStopMarker` | little: regexes per line, the same weakness as today | |
| **Vim** `foldmethod`, **Emacs** imenu, hideshow, `treesit` | fold by indent, marker, syntax or an expression; imenu lists definitions per mode; Emacs 29 builds tree-sitter in | the taxonomy (indent, marker, syntax, expression); that two mature editors converged on tree-sitter | |
| **Universal Ctags** | about 150 languages, hand-written and regex parsers (**optlib** declares new ones without code); emits name, kind, scope, line, end line, signature | the **kind and scope** fields; a second, independent opinion to check our outlines against on real repositories (S3) | GPL: usable as an external tool for checking, not linked |
| **GitHub Linguist** | detects the language by modeline, filename, shebang, extension, then heuristics and a classifier; `languages.yml` maps them | the **detection order** and its data, instead of a `.py` suffix test | Ruby; the data file is what is useful |
| **JSON Pointer** (RFC 6901), **XPath**, Markdown heading anchors | standard ways to name a place in structured data and documents | **names for blocks of data formats**: `/spec/containers/0`, `/project/dependencies/dependency[2]`, `#install` | |
| **GumTree**, **difftastic** | tree differencing with move and rename detection (difftastic uses tree-sitter) | reconciliation over trees later (LAYERED_DOCUMENT.md, "Prior art"), and further evidence for tree-sitter as the substrate | |

**What the prior art agrees on.** (1) Discovery is a per-language plug-in behind one interface (Lexilla, LSP, tree-sitter, ctags). (2) There is a
fallback chain from a real parser down to indentation (VS Code, Vim). (3) The long tail is served by declarations, not code (Notepad++'s UDL,
KSyntaxHighlighting's XML, ctags' optlib). (4) Names and kinds come from a parser or from queries over one (LSP, tree-sitter's `tags.scm`); fold
levels alone do not give them. (5) Language detection is its own step (Linguist).

## 4. The design

### 4.1 One result, the outline

Every provider returns the same thing: a tree of **outline nodes**.

```cpp
struct OutlineNode {
    std::string kind;              // the LSP symbol-kind vocabulary, lower-case: "function", "method", "class", "namespace", "module", "struct",
                                   // "interface", "enum", "constant", "property" (a key), "field"; plus "heading" (Markdown), "element" (XML),
                                   // "region" (a marker region), "test" (a TEST(...) or test_ function)
    std::string name;              // the leaf name, never empty for a block that can carry an identity (a provider that cannot name a node marks it
                                   // anonymous: kind kept, name "", never a block for identity; section 6, R-BLK-4)
    std::string qualifiedName;     // the path to it: "Parser::term", "spec.containers[0]", "Install/From source"
    int first = 0, last = 0;       // the whole span, 1-based lines, decorators and doc comments included (LSP `range`)
    int nameLine = 0;              // where its name or signature is (LSP `selectionRange`)
    int bodyFrom = 0, bodyTo = 0;  // what a fold hides (0 when nothing can be hidden)
    std::string signature;         // the header, whitespace collapsed: identity rule 1 compares it
    std::vector<OutlineNode> children;
};
struct Outline { std::string language, provider; std::vector<OutlineNode> nodes; bool partial = false; };   // partial: syntax errors were recovered
```

Folding and identity are **two policies over one outline**: a fold policy picks the nodes whose bodies may be hidden (today: outermost functions,
bodies of three lines or more); an **identity policy** per language picks the nodes that carry identities (today: function-like nodes at any depth
that `all` reaches; for YAML, perhaps mappings two levels deep; for Markdown, headings). The canvas's `SYMBOL name` resolves against the qualified
name, so `Parser::term` and a free `term` can no longer be confused.

### 4.2 Providers, chosen per path

```cpp
class OutlineProvider {
public:
    virtual ~OutlineProvider() = default;
    [[nodiscard]] virtual std::string name() const = 0;                       // "braces@1", "indent@1", "treesitter-rust@0.23", "yaml@1"
    [[nodiscard]] virtual Outline outline(std::string_view text) const = 0;   // pure, total (never throws), deterministic, O(n)
};
class Languages {                                                              // the registry
public:
    void add(std::string language, std::shared_ptr<const OutlineProvider>, int priority);
    [[nodiscard]] std::string detect(std::string_view path, std::string_view firstLine) const;   // Linguist's order: modeline, filename, shebang, extension
    [[nodiscard]] Outline outline(std::string_view path, std::string_view text) const;          // the best provider, falling back down the chain
};
```

The chain, best first: a **tree-sitter** provider where one is built in for the language; a **dedicated** provider for a well-specified data format;
a **declarative** provider (section 4.3); the **braces** or **indentation** heuristic (today's code, kept as the last resort, so no language is
ever worse than today); nothing (the file is loose text). The core stays pure: every provider is a function of the text. LSP outlines (E1) come in from
outside as an `Outline` value, never by the core calling a server.

`foldRegions(text, python, all)` stays as a wrapper over the heuristic providers, because Sub0Squad calls it 19 times; new code passes a path.

### 4.3 Declarative providers for the long tail

A language definition as data (JSON, read once), in the spirit of Notepad++'s user-defined languages and KSyntaxHighlighting's regions:

```json
{ "language": "cmake", "extensions": [".cmake"], "filenames": ["CMakeLists.txt"],
  "comments": { "line": ["#"], "block": [["#[[", "]]"]] }, "strings": [["\"", "\"", "\\"]],
  "blocks": [ { "open": "^\\s*function\\s*\\(\\s*(?<name>\\w+)", "close": "^\\s*endfunction\\b", "kind": "function" },
              { "open": "^\\s*macro\\s*\\(\\s*(?<name>\\w+)",    "close": "^\\s*endmacro\\b",    "kind": "function" } ],
  "offside": false }
```

Strings and comments are lexed first, so a keyword or brace inside them never opens a block (the failure in section 2). This serves CMake, shell,
SQL, Makefiles, INI and TOML, Lua, Fortran and anything a user adds, with no compiled code.

### 4.4 Data formats and documents

Small dedicated providers, because the formats are specified exactly and their naming is standard:

| format | nodes | qualified name |
|---|---|---|
| JSON (and JSONC) | objects and arrays as `property` nodes | JSON Pointer: `/spec/containers/0/image` |
| YAML | mappings and sequences by indentation; block scalars (`|`, `>`) kept whole; one tree per `---` document | the same pointer form, with `#n` for the n-th document |
| XML and HTML | elements | `/project/dependencies/dependency[2]`, or `#id` when the element has an `id` |
| Markdown | headings by level (ATX and Setext); fenced code blocks as children, **outlined in their own language** (an injection) | the heading path: `Install/From source` |
| TOML, INI | tables and sections | `tool.ruff`, `[section]` |

Markdown matters beyond code: the backlog and these design docs become layers anchored to headings (BACKBONE.md section 8: "docs/BACKLOG.md as a
markdown item source"), and a prose-first reader (U9) needs headings as blocks.

### 4.5 tree-sitter as an optional backend

A separate target (`sub0canvas::treesitter`), as the GitHub adapter is, so the core never needs it and Sub0Squad links it only when it chooses. Per
language it holds a grammar and a query; where an upstream `tags.scm` or `outline.scm` exists it is used as is, so the project writes queries only
for kinds those miss. Languages are added **by measurement**: S3's real repositories, compared against the heuristic and against Universal Ctags,
show which languages the heuristic gets wrong enough to justify a grammar. Error recovery means a file in the middle of an edit (the normal state for
an agent or an editor) still has its blocks, marked `partial`.

**This is a decision for the owner** (BACKBONE.md section 11, question 8): it is a download and a build-time cost per grammar.

### 4.6 What a change of provider does to identity

Moving a language from the heuristic to tree-sitter changes spans (decorators now inside, nested methods now blocks). Identities must survive it:
the snapshot records the provider of each language (`index.outliners: {"cpp": "braces@1"}`, BACKBONE.md section 7), and when it changes, the next
update reconciles old blocks with new ones by the usual rules (signature, then name, then body), logging `kept` or `resigned`, never retiring a block
just because the provider changed. A block the old provider did not see is `added`; one it saw and the new one does not is reported, not silently
retired, so the change is reviewed.

### 4.7 Who decides: structure is derived, identity granularity is the document's, folding is the caller's

Today one call (`foldRegions(text, python, all)`) answers three questions, and its `all` flag lets a caller change the answer to the second. They have
different owners, and mixing them is what would make identities depend on who asked:

| question | decided by | why | where it lives |
|---|---|---|---|
| **What exists**: the blocks and sub-blocks of a text (the outline) | **derived** from the content by the language's provider; never a caller's choice | identities attach to blocks; if a caller could change what a block is, two callers would see two documents with different ids, and every layer would anchor differently depending on who wrote it | a pure function of (text, language, provider version); the provider is recorded in the snapshot (4.6) |
| **What carries an identity**: which outline nodes are blocks in the index (functions only, or methods too; YAML mappings to depth 2; Markdown headings to `###`) | **the document's policy**, per language, set once in the document's configuration | one document must have one identity space; changing granularity is a migration, reconciled and reported like a change of provider (4.6), never a per-request option | the document configuration (`.sub0canvas/config.json` or the store's first events), recorded in the snapshot (`index.identity: {"python": ["function", "method"]}`) |
| **What is shown**: which nodes are folded or open, to what depth, within what budget | **the caller**, per view: a person clicking, an agent's READ request, a budget, the focus from layers (the anchors of the reader's inbox open their blocks) | presentation must never change the document; two readers looking differently at one document is normal | a parameter of the view (`ViewSpec`: open nodes, depth, budget, focus query); remembered, if at all, as a reader's view state, never as an event on the document |

Two consequences:

* **An author shapes structure through the content, not through the API.** An explicit region (`// #region parsing` ... `// #endregion`,
  `<!-- block: install -->` in Markdown) is part of the text, so it is reviewed, versioned and seen by every reader alike; the provider derives a
  `region` node from it. An agent or a person who wants different structure proposes a text change or a policy change (both reviewable), never a
  private override.
  **As built (2026-12-02), part of it:** `nestInMarkerRegions` (blocks.hpp) does this for `// #region` lines over any outline, only when asked. A marker
  inside a block is left to the block; markers are found by line, so one written inside a multi-line string counts (R-BLK-5 is not met for markers). The block
  index, fold views and claims do not use regions yet, and the Markdown `<!-- block: -->` form is not read.
* **`all` stops being a caller's flag.** "Worth folding" (bodies of three lines or more) is a fold policy of the view; "addressable by name" is every
  node of the outline. `SYMBOL name` and identities use the outline; folded views apply the caller's fold policy on top. `foldRegions(text, python,
  all)` remains as a compatibility wrapper (Sub0Squad), and new code asks for the outline and a view separately.

R-BLK-11 and R-BLK-12 (REQUIREMENTS.md) state this as checks: the same text gives the same outline and the same identities whatever view is asked for,
and no view request changes the document or its history.

### 4.8 One file, several languages; and discovery that arrives in pieces (owner, 2026-12-01; design only, nothing built)

**Mixed-language files.** An HTML page is markup with JavaScript, CSS and other languages inside it (`<script>`, `<style>`, inline `style=` and `on...=`
attributes, JSON data blocks, templates). Its blocks are found by **content**, not only by the extension: the outline of a page is the element tree, and
each embedded region is handed to the provider of its own language (an injection, as Markdown's fenced code already is in 4.4), so a `<style>` rule, a
script function and a markup element are all blocks with stable identities and qualified names (`#app/script[1]/render`, `#app/style[1]/.counter`).
Two consequences follow. A `<style>` block is addressable, so a writer can own it as a section, which is what the page skeleton lacks today (Sub0Squad
GW27 (a): the style is an empty comment nobody is asked to write). And `expandSkeleton` (4.7's caller) chooses the placeholder language **per region**,
not per file extension: the C++ fault that built a script outline for `.html` (rows 102 and 103 of Sub0Squad's INTERVENTIONS) is the extension-only
choice, and region-by-content is the lasting mend. The same applies to a Markdown file with fenced code, a Vue or Svelte single-file component, and a
JSON-in-script block.

**Incremental, prioritised discovery.** A large repository opened for the first time cannot wait for every file to be parsed. Discovery is **asynchronous
and incremental**, and ordered by what is in view:
1. the root structure first: the directory tree and each file's language, then each file's top-level blocks;
2. blocks in or near the current view(s) (an open file, the files around the cursor or the selected block, the files a writer holds) are parsed ahead of
   the rest, and then outward: a block's children, then the neighbours, then the rest of the tree by distance from the views;
3. a view that moves re-prioritises the queue; work already done is kept (an outline is a pure function of the text, so a finished one is cached by the file's
   content id and never recomputed);
4. a consumer sees every block as `pending`, `partial` or `complete` with the provider that produced it, so a half-discovered tree is honest about itself
   and a later provider or a deeper pass changes spans by the reconciliation of 4.6, never silently.
The core stays pure and synchronous per file; the scheduling (the queue, the priorities, the threads) is a separate layer over `OutlineProvider`, and a
caller may still ask for one file's outline now. Whether the scheduler lives in the library or in a consumer is open; it is needed first by the viewer
over a large new git project and by the portal's file views.

## 5. Order of work

1. **D0, the seam** (no new dependency): `OutlineNode`, `Outline`, `OutlineProvider`, `Languages`; today's heuristics as `braces@1` and `indent@1`;
   every internal caller passes a path; `foldRegions` becomes a wrapper; byte-identical output on every existing test and on the golden replay. Then
   fix the measured faults of section 2 inside the heuristic providers (block comments, generic names, arrow functions, Go receivers, decorators),
   each with a conformance case. Built: section 2.1.
2. **D1, the conformance corpus**: `fixtures/languages/<language>/*.{ext}` with a hand-checked `outline.json` each (R-BLK-7), for C++, C, Python,
   JavaScript, TypeScript, Rust, Go, Java, C#, JSON, YAML, XML, Markdown, CMake. Any provider runs against it; a provider is adopted for a language
   only when it scores at least as well as the one it replaces.
3. **D2, data formats and declarative definitions**: the dedicated providers of 4.4 and the definition reader of 4.3.
4. **D3, tree-sitter** (after the owner's answer and S3's numbers): the optional target, languages chosen by measurement.
5. **D4, regions and incremental discovery** (4.8; later, after the store phase): embedded-language regions in HTML first (script, style, inline
   attributes), the per-region skeleton placeholder, then the prioritised discovery queue with `pending`, `partial` and `complete` states.

D0 should land **before S1 and G1** build further on `foldRegions`: both replay many files and would carry today's faults into history.

## 6. Requirements (summarised; REQUIREMENTS.md, R-BLK, is the list)

Every provider, whatever its technique: deterministic; total (any input, never throws; `partial` on errors); linear; nodes nest (a child inside its
parent, siblings disjoint, spans within the file); a node that carries an identity has a name; strings and comments never open a block; names stable
under body edits; decorators and doc comments inside the span. The conformance corpus checks all of these per language, so swapping a provider is a
measured, test-gated change, not a hope.

## 7. Robust structure: options and a shootout (2026-12-03; design, nothing built)

**Decided since (2026-12-03, [DECISIONS.md](DECISIONS.md) 12):** Python takes the tree-sitter provider of 7.10. The options, scores, slices and owner
decisions of 7.1 to 7.9 are the record of how it was chosen; our own lexical layer (option G) is not being built.

Python first. The faults belong to the technique, so the brace languages have the same class of fault. Unmarked claims were checked by reading the code
at `5bbcb7c`. Claims marked *inferred* need measuring before anyone relies on them.

### 7.1 The problem, measured

A scratch probe (not committed; slice L2 commits it) ran `indent@3` against CPython 3.14.5 `ast` as truth. The corpus was 720 standard-library files
and 331,439 lines: 16,514 methods and top-level defs, 642 nested defs and 2,864 classes. Class end lines were not judged.

| fault | CRLF (713 of 720 files as installed) | LF | cause |
|---|---|---|---|
| def ends at an early line | 4,967 (about 29%) | 110 | CRLF: `firstNonBlank` (blocks.cpp:19) does not count `\r` as blank, so a blank line ends the block. LF: 78 a closing line of a multi-line signature at the def's indent or similar, 32 a column-0 line inside a string |
| signature lines folded into the body | 507 of 507 | 507 of 507 | `bodyFrom` is the line after `def`; `signature` is that one line |
| nested def not found | more "found", only because of the early end | 620 of 642 | by design: the scan resumes after the outer body (`i = lastBody`) |
| phantom def inside a string | 121 | 81 | `indentProvider` tracks no strings |
| wrong name | 4 | 4 | not investigated |
| def missed: outline / fold targets | 0 / 3 | 0 / 3 | |
| class missed in fold targets | 98 | 124 | *inferred*: `indentTargets` skips headers inside a def span and needs the `:` on the header line |

The root is a shape, not one bug. The library holds four string-and-comment scanners with different rules (`braceDelta`, `blankBlockComments`, the loops
of `definesOnOneLine`, `scan::trackMultiline`), and `indentProvider` uses none of them. The brace provider has the same class of fault:
* CRLF defeats the Allman rule (2.1);
* a Rust lifetime opens a character literal;
* raw strings and template literals are read by a quote rule that works one line at a time;
* a C++ signature over several lines is read as one line;
* nested functions are not nodes.

| fault | folding | `SYMBOL` edits (canvas.cpp) | claims | identity |
|---|---|---|---|---|
| early end | hides part of a function; the rest shows as loose text | replaces `first..bodyTo` (line 83): the old tail stays below the new body, a wrong write | a marker after the early end becomes a claimable region (claims.cpp:541 reads this outline) | span and body hash depend on where blank lines fall; nested defs after the end surface as top-level blocks |
| signature in body | a signature view shows `def f(` alone | | | a parameter change on a later line counts as a body change: identity rule 1 sees less |
| nested def missing | not a target | no match, so the function is **added** at the end of the file (line 85): a duplicate | not claimable | no identity of its own |
| phantom def | folds a string | can replace lines of a string | | an identity that is not code, churning as the string changes |
| wrong name, missed class | wrong or missing target; methods not grouped | the first leaf match wins: the wrong block | | identity rule 2 misled |

A streaming consumer sees files broken in the middle of an edit (an open `"""` or bracket). `claims.cpp:564` refuses a write whose result is `partial`
when the text before the write was not. So a false `partial` refuses good writes, and a missed one lets broken structure through.

### 7.2 What "robust" means

Each bar is per language, measured by the conformance harness (D1) against a truth (7.7). The bars are the acceptance tests of the slices.

| # | requirement | bar |
|---|---|---|
| RB-1 | LF, CRLF and mixed endings give one outline; a BOM is skipped; a lone `\r` is blank, not a line break (line numbers stay git's) | 100% equal |
| RB-2 | `def`, `async def` and `class` are found at every depth | recall and precision ≥ 99.9%; 0 phantoms in strings or comments |
| RB-3 | first line includes decorators; last line is the last statement (`end_lineno`); a header-end line is recorded | ≥ 99.9% exact per field; containment 100% |
| RB-4 | names and qualified names (`Class.method`, `outer.inner`; `if` and `try` are transparent) | ≥ 99.95% exact |
| RB-5 | the signature is the whole header, collapsed | 100% |
| RB-6 | valid input is never `partial` | 0 on the intact corpus |
| RB-7 | broken input (7.7): (a) never throws; (b) blocks ending before the damage keep exact spans and names; (c) `partial` names the first unparsed line, at or before the damage; (d) every line is in a complete block, loose text, or the one `unparsed` node | (a) 100%, (b) ≥ 99.9%, (c) 100% when unbalanced at the end, (d) 100% |
| RB-8 | a partial outline never retires: blocks at or after the first unparsed line are held by the index; a `SYMBOL` landing there is refused, not appended | 100%, mutation corpus replayed through `BlockIndex` |
| RB-9 | a body edit moves no other block; a change of provider keeps blocks by 4.6 and reports the rest | 100%; ≥ 99% kept, every other block reported |
| RB-10 | linear time; no allocation per character | ≤ 1.5 × `indent@3` / `braces@5` time on the bench rows (to be measured); memory O(lines) |
| RB-11 | a new language of an existing family is added by data only | a second language on each engine |

RB-7(d) is the "never hide or mis-assign" rule. A view may still fold the `unparsed` node (FOLDING.md 14.2), labelled with its first line. It is
never inside a block and never carries an identity.

### 7.3 Options

**A. Harden the line heuristics.**
* What it is: blank `\r`; reuse `trackMultiline` in `indentProvider`; count brackets to find the end of a header; recurse for nested defs.
* Pros: small; no dependency; spans move least.
* Cons: adds a fifth scanner with its own rules; each fix is local to one provider; behaviour on broken input stays undefined.
* Measured faults fixed: CRLF, signatures and nesting. Phantoms and column-0 strings only as far as the tracker is exact.
* Cost S. Pure and deterministic; wasm as today. Recovery: none. Identity: a small migration per fix.

**B. One shared C++ lexical layer, thin structure per language.**
* What it is: one pass per text gives, for each line:
  * the indentation column (tab to 8, form feed);
  * whether the line starts inside a string or comment, and the line of the opener;
  * the bracket depth at the start of the line;
  * whether it continues the previous logical line (a backslash or an open bracket).
* Tokens covered: strings with every prefix, in triple, raw and nested forms (`f"{x["a"]}"` under PEP 701; `t` strings in 3.14; template literals),
  comments and brackets. A language's lexical facts are a small table.
* Structure engines sit on top: offside (Python), braces (the C family), and later keyword-end (Ruby, Lua, CMake) and markup. Naming stays per
  language and small.
* Pros: every row of 7.1 has its cause in this layer; one scanner replaces four; the lexer knows where an unclosed construct opened, which RB-7 needs;
  linear and light on allocation by construction (*inferred* until measured).
* Cons: some structure is not lexical (decorators, soft keywords); recovery has to be designed (7.4).
* Measured faults fixed: all of 7.1 for Python; for braces, CRLF, raw strings, lifetimes, template literals and multi-line headers.
* Cost M. Pure and deterministic; wasm as today. Identity: one migration per language (4.6).

**C. A hand-written parser per language** (recursive descent over B's tokens).
* Pros: exact on valid Python; kinds come free.
* Cons: L per language. Error recovery is the hard part and is different for each grammar. C++ cannot be parsed without its preprocessor and types, so
  it stays heuristic. An outline needs headers and spans, not expressions.
* Measured faults fixed: all of them on valid input. Pure. Identity: as B.

**D. tree-sitter backend** (4.5).
* Pros: real trees, nesting and names through upstream queries; the editors' consensus; many grammars; incremental reparsing for streamed edits.
* Cons:
  * a dependency per grammar (owner approval, pinned; generated C whose size needs measuring), and C code rather than the backbone's own;
  * spans move between grammar versions;
  * on broken input, ERROR nodes may swallow neighbours (*to be measured*);
  * time and memory of a full tree per file at 10^9 lines are unmeasured.
* As an optional target, two builds can give two identity spaces, which conflicts with 4.7 (7.6).
* Measured faults fixed: all on valid input (*inferred*). Deterministic per pinned grammar. Wasm builds of the runtime exist (*inferred*). Identity: a
  migration per grammar bump.

**E. An out-of-process parser behind the seam** (CPython `ast`, clangd, an LSP).
* Pros: the truth itself, on valid input.
* Cons:
  * `ast` refuses broken text, which is the consumer's normal state;
  * it is a process and I/O, so it can never be in the core (at most a value passed in from `app/`, as E1 says);
  * its output depends on the interpreter version (decorator and end lines changed in 3.8);
  * slow at scale, and it is not the C++ backbone.
* Measured faults fixed: none on broken input. Its role is test truth, not a provider.

**F. Declarative grammar data** (4.3 grown into KSyntaxHighlighting-style rules).
* Pros: data-driven; covers the long tail; a user can extend it.
* Cons: 4.3's regex per line repeats today's weakness for multi-line headers. `std::regex` has no named groups (4.3's example uses them) and no
  linear-time guarantee, so it needs an engine of our own or an approved one. Offside nesting and naming are not regex rules.
* Measured faults fixed: strings and comments; not nesting, not headers. Cost M for the engine.

**G. Hybrid.** B, with B's lexical tables written in F's data format. D runs only in the harness, as a second implementation, and is adopted for a
language only by measurement.
* Pros: B's correctness and cost, F's long tail for the lexical part, and a seam proved by two implementations.
* Cons: M, plus designing the data format. The tree-sitter arm needs approval.

### 7.4 Error recovery (B, C, G)

An unclosed string or bracket runs to the end of the text, and its opener is the first unparsed line (`Outline::partialFrom`). Before that line the
outline is complete. From it to the end is one `unparsed` node.

A resync may return the later top-level blocks marked `uncertain`: readable and addressable, but they neither create nor retire identities (RB-8).
* For a string: resync at a column-0 `def`, `class` or `@` line (parso works this way: *inferred* from its documentation).
* For a bracket: one whose following lines dedent to an enclosing scope and start a definition is closed at the line before that definition.

### 7.5 Shootout

Each option is scored 1 to 5 per criterion; the total is Σ weight × score / 5. Scores marked * are inferred and will be replaced by the spike's numbers.

| criterion | W1 | A | B | C | D | E | F | G |
|---|---|---|---|---|---|---|---|---|
| K1 correct on valid input | 20 | 3 | 4 | 4 | 5* | 5 | 3 | 4 |
| K2 broken input (RB-7, RB-8) | 20 | 2 | 4* | 3 | 4* | 1 | 3 | 4* |
| K3 identity stability | 10 | 4 | 4 | 3 | 3 | 2 | 4 | 4 |
| K4 performance at scale | 15 | 5 | 5* | 4 | 3* | 1 | 3 | 5* |
| K5 purity, dependency, determinism, wasm | 10 | 5 | 5 | 5 | 2 | 1 | 4 | 5 |
| K6 cost to build and keep | 10 | 5 | 3 | 1 | 3 | 3 | 3 | 3 |
| K7 breadth, data-driven, extensible | 10 | 2 | 4 | 1 | 5 | 2 | 5 | 5 |
| K8 nesting, names, kinds | 5 | 2 | 4 | 5 | 5 | 5 | 3 | 4 |
| **total (W1)** | | 69 | 83 | 65 | 76 | 48 | 68 | **85** |

Other weights:
* W2, correctness first: K1 35, K2 25, K3 10, K4 10, the rest 5 each.
* W3, breadth and cost: K1 15, K2 10, K3 to K5 10 each, K6 20, K7 20, K8 5.
* W4, dependencies cost nothing (owner approves): K1 25, K2 20, K3 10, K4 15, K5 0, K6 10, K7 10, K8 10.
* Last column: D at its best case under W1 (K2 5, K3 4, K4 4).

| option | W2 | W3 | W4 | D best case (W1) |
|---|---|---|---|---|
| A | 63 | 71 | 64 | |
| B | 82 | 80 | 81 | |
| C | 69 | 55 | 64 | |
| D | 82 | 76 | 82 | 85 |
| E | 57 | 50 | 47 | |
| F | 65 | 72 | 68 | |
| G | **83** | **84** | **83** | 85 |

G wins under every weighting, but not by much. B and G are one family. Against D, the lead is one point under W2 and W4, and D ties G at its best
case. The winner turns on three inferred numbers: D's behaviour on broken input, D's speed, and B's recovery. The spike measures exactly those. E loses
on every weighting because it fails on broken input.

### 7.6 Recommendation, and amendments to section 4

**G.** The core gets one lexical layer whose language facts are data, an offside engine for Python, then the brace engine rebuilt on the same layer.
tree-sitter enters as a harness arm and is adopted per language only where it beats G on D1. `ast` is test truth only, run in `tools/`.

Amendments to section 4:
* **4.2:** the last resort should be the lexical layer with a generic engine, not "today's code, kept". Keeping it breaks the clean-ship rule, and it
  is worse on every row of 7.1.
* **4.3:** rules should match the lexer's tokens, not raw lines with regexes.
* **4.5:** "best first" should be measured, not assumed. The provider for a language is document policy recorded in the snapshot, never "whatever is
  linked".
* **4.1:** a single `partial` flag is too little. Add `partialFrom`, the `unparsed` node, `uncertain` and a header-end line (beside FOLDING.md 14.4's
  `closer`).
* **4.6:** add RB-8.

What would change my mind:
* tree-sitter meets RB-7 better than G, and its time is within 2 × G's: choose D for Python and C++, with G for the long tail.
* G misses RB-2 or RB-3 after its slice by more than 0.5 points on Python: either add C's parser over G's tokens for Python only, or choose D.
* G's first slice costs more than RB-10 allows and profiling cannot recover it: reopen the comparison with A against D.

### 7.7 Deciding by evidence

**Spike.**
* Python corpus: the 720 installed standard-library files, LF and CRLF. Truth comes from `ast` (decorator lines, `end_lineno`, nesting); a tenth of
  the files are hand-checked against it.
* Mutated corpus, seeded from `bench/rng.hpp`: 20 truncation points per file, single-line deletions, an unclosed `"""` and an unclosed `(` inserted.
  The truth for a mutated file is the intact file's outline up to the damage.
* C-family corpus: this repository, Sub0Platform and simdjson, with hand-checked D1 outlines. A clang AST or ctags truth needs a tool the owner
  approves if it is not installed.
* Measured: RB-1 to RB-10. Timing uses the `foldRegions` bench rows plus a row that runs the lexer alone.
* Arms: A (the floor), G, and D if approved.
* Kill criteria:
  * an arm is dropped if it misses RB-7(d) on more than 0.1% of mutations, or exceeds RB-10 by more than 2 ×;
  * D is dropped if a grammar's build-size or link cost (to be measured) is unacceptable to the owner;
  * G is dropped if its Python recall or exactness is more than 0.5 points below D's.

**Slices**, each test seen failing first.

| slice | what | tests |
|---|---|---|
| L0, now, whatever is chosen | `\r` blank in `firstNonBlank` and the Allman rule (`indent@4`, `braces@6`); a `SYMBOL` that matches no block is refused, not appended, when the outline is partial or a `def`/`class` line of that name exists | `crlf-outline-equals-lf`, `symbol-nested-def-refused`, byte-identical dump on LF files |
| L1 | strings tracked in `indentProvider` (stops phantoms and column-0 early ends; its tests carry over to L4) | `python-col0-string`, `python-def-in-string-no-block` |
| L2 | the Python harness: committed sample, ast-generated truth, metrics in `perf/metrics.json` | D1 rows for Python |
| L3 | the lexical layer and its data tables for Python and the C family | `lex-string-prefixes`, `lex-fstring-nested`, `lex-continuation`, `lex-unclosed-names-opener` |
| L4 | `python@1` on the offside engine: nesting, header end, whole-header signature; `indent@3` and the Python branch of `trackMultiline` removed; `index.outliners` and the migration in one reviewed batch | `python-multiline-signature-stays`, `python-nested-def-target`, RB-2 to RB-6 |
| L5 | `partialFrom`, `unparsed`, `uncertain`; the index holds blocks after the first unparsed line; claims and `SYMBOL` honour it | `unbalanced-tail-folded`, RB-7, RB-8 |
| L6 | the brace engine on the lexer: the four scanners removed | `raw-string-braces-ignored`, `cpp-multiline-signature`, byte-identical dump except listed fixes |
| L7 | the tree-sitter arm in the harness (if approved) | the same D1 rows |
| L8 | the public data format; a third language added by data only | RB-11 |

L4 makes nested names addressable, which makes duplicate leaf names common. It lands after FOLDING.md C1 (ambiguous names refused, `name@line`).

### 7.8 Owner decisions (default in bold)

| # | decision | default | alternative |
|---|---|---|---|
| 1 | direction | **G** | D for Python and C++ |
| 2 | tree-sitter runtime and the Python and C++ grammars for the spike | **approve, harness only, never linked by the core** | no arm |
| 3 | truth tool | **local CPython `ast` under `tools/`; a PSF-licensed sample and its truth committed; the full run local only** | hand-checked only |
| 4 | Python identity policy | **function, method and nested function carry identities; class is a container** | classes too |
| 5 | unparsed tail | **foldable, labelled with its line, never a block** | always shown |
| 6 | signature is the whole header | **yes, in L4's migration** | first line |
| 7 | performance bar | **≤ 1.5 × today on the bench rows** | ≤ 1.2 × |
| 8 | lone `\r` | **blank, not a line break** | a line break |

### 7.9 tree-sitter, measured (2026-12-03, after 7.1 to 7.8 were written)

The owner's leaning: "Tree-sitter sounds like a good call here", and the download approved. A scratch build (tree-sitter v0.27.2 with tree-sitter-python v0.25.0,
C sources compiled directly; **in neither project**) ran the corpus of 7.1 with the same truth. Where this subsection and 7.5 disagree, these numbers are measured
and 7.5's starred scores for D were not.

| valid input | `indent@3` CRLF | `indent@3` LF | tree-sitter, either ending |
|---|---|---|---|
| defs ending at a wrong line | 4,967 | 110 | 0 |
| multi-line signatures folded into the body | all | all | 0 |
| nested defs found, of 642 | (inflated by early ends) | 22 | 642 |
| phantom defs in strings | 121 | 81 | 0 |

Broken input: 571 files, one line inside one function damaged per file (seeded, LF); counted are the *other* functions whose start and end stay right (for the cut,
those above it). The truth is the intact file.

| damage | `indent@3` | tree-sitter | tree-sitter says something is wrong |
|---|---|---|---|
| unclosed bracket | 99.05% | 97.19% | 497 of 571 |
| unclosed `"""` | 99.05% | **55.09%** | 550 of 571 |
| file cut mid-function | 99.04% | 99.80% | 318 of 571 |

`indent@3` never reports damage, and keeps its numbers under an unclosed quote partly because it ignores strings, which is also why it finds phantoms.

Speed, a full parse of the 12.5 MB corpus, one thread, three runs: `indent@3` blocks 13 ms, fold targets 32 to 37 ms; tree-sitter 854 to 884 ms, parse only. Roughly
25 to 65 times slower from scratch. Incremental reparsing after an edit was **not** measured. Object files at -O2: runtime 231 KB, Python grammar 484 KB. The C++
grammar was downloaded and not yet built or measured.

**What it changes.** D's correctness on valid input is confirmed. Its broken-input and speed scores were too generous: with K2 3 and K4 2 in place of the starred 4
and 3, D totals W1 69, W2 75, W3 72, W4 75, against G's 85, 83, 84, 83, and 7.6's "D if within 2 x G's time" is not met unless incremental parsing closes the gap.
G's own scores are still inferred, since nothing of it is built. So the choice open to the owner is:

| choice | for | against |
|---|---|---|
| **G, with tree-sitter as a harness arm and per-language option** (default) | keeps speed and purity; one C++ implementation; D remains one measured step away | we write and keep the lexical layer; its correctness is still to be shown |
| tree-sitter for Python and C++ with a safeguard for broken files (keep the last good outline outside the damaged region, from the previous parse or the lexical layer) | exact on valid files now; many languages | the safeguard is itself most of the lexical layer's job; two sources of spans; the speed cost; C dependencies |
| tree-sitter alone | least own code | loses up to half the other functions on an unclosed string |

Not measured: the safeguard, incremental parsing, C++, memory, WebAssembly. L0 (the line-ending fix) is worth doing whichever is chosen.

### 7.10 Half-written files: recovery around tree-sitter, and the optional provider (2026-12-03)

The owner asked whether the licence allows patching tree-sitter to close the half-written gaps of 7.9, perhaps for upstream, and to add it through CPM.

**Licence.** tree-sitter, tree-sitter-python and tree-sitter-cpp are MIT: modifying and redistributing them is allowed if the copyright and permission notices travel
with them. **Contribution.** tree-sitter's contributing guide forbids a coding agent opening issues or pull requests or reviewing there, forbids pasted model text, and
requires AI use to be disclosed; anything sent upstream is the owner's to write and send.

**No patch.** The large loss was the unclosed `"""`: the next docstring closes the string, so what follows reads as code with its quotes inverted. That is a correct
reading of the damaged text. A scanner that guessed otherwise would change how some valid files parse, and error recovery inside the runtime cannot undo a token that
lexed cleanly. The caller knows more: declarations start lines. So the recovery is ours, runs only when the parse reports an error, and leaves the C sources unmodified:
cut the text where declarations start at one indent, parse each piece alone, cut a damaged piece again one level in, and in a piece with nothing left to cut replace
with `pass` one line that could have left something open, nearest the error first, until the piece parses. Line numbers never move.

Measured on 571 stdlib files, one line of one function damaged per file; the share of *other* functions whose start and end
stay right. The recovery column is the built provider. The last three kinds were added after the first prototypes but were seen while the method was shaped, so they are not a
blind test.

| damage | `indent@3` | tree-sitter alone | with recovery |
|---|---|---|---|
| unclosed bracket | 99.05% | 97.19% | 99.70% |
| unclosed `"""` | 99.05% | 55.09% | 99.67% |
| file cut mid-function | 99.04% | 99.80% | 99.80% |
| half a call, `call(first, [second,` | 99.05% | 91.28% | 99.70% |
| `if ready` with no colon | 99.05% | 96.04% | 99.70% |
| unclosed `"` | 99.05% | 96.13% | 99.70% |

Valid files never enter it. The built provider on the 571 intact files, CRLF and LF, differs from CPython only in 48 blocks that also take in the indented comments
after them, as `indent@3` does. A damaged file costs about 6 ms on average, 105 ms at worst in the corpus.
This replaces 7.9's second row's "keep the last good outline" safeguard, and its objection that the safeguard is most of the lexical layer: the recovery is about a
hundred lines and needs no previous version.

**Built.** `treesitter/` holds `sub0canvas::treesitter`, provider `treesitter-python@1`, behind `SUB0CANVAS_USE_TREE_SITTER` (on in this repository's build, off for a consumer), with tree-sitter
v0.27.2 and tree-sitter-python v0.25.0 through CPM and the test `test_treesitter`. It is outside `lib/`, so the library stays free of C and third-party parsers.

**Not yet true.**

* Nothing uses it by default, and it cannot be chosen everywhere: folding (`outline.cpp`) calls `indentProvider()` and `defaultLanguages()` directly. Choosing a
  provider through the canvas, folding and edit paths is the next step before this can be called native use.
* `foldTargets` gives classes only, not the leading comment and import targets of `indent@3`.
* C++ is not covered: the recovery's cut points are Python's, and the C++ grammar has been neither built nor measured.
* Speed (7.9) is as before for valid files; incremental reparsing, memory and WebAssembly are not measured.
* Damage in two places, or over several lines, is not measured.
* Before a caller can register it everywhere, `partial` needs one meaning: it sets it on any syntax error, while folding (`outline.cpp`) and claims read it as
  "region markers unbalanced" and would warn on, or refuse, every half-written edit.
* Spans differ from `indent@3`'s where they change identity: the body of a multi-line signature starts after the signature, decorators over several or blank
  lines belong to the block, class targets start at their decorator, and non-ASCII names are whole.
* The cuts are chosen on the text of a line, so in damaged text a `def` at the cut indent inside a later string is read as a declaration.
* Damaged text over 256 KiB, and a piece no one-line change makes readable, get `indent@3`'s functions.
* It is not a module of `cmake/modules.cmake`, so no area gate runs `test_treesitter`.
