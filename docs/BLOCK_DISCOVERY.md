# Block discovery: finding the blocks of any language

Status: partly built (2026-12-01). Section 2 is the limits measured against v0.2.1, and section 2.1 says what D0 changed and what is left. It answers the
owner's note that folding needs language-aware processing (YAML, XML, JSON, Rust, Python, C++, JavaScript, TypeScript and more), that Notepad++ has an
extensible mechanism, and that existing tools should be drawn on rather than reinvented. It extends [BACKBONE.md](BACKBONE.md) (section 14, amendment A8)
and [SCALE.md](SCALE.md) (section 4, "block discovery") and states its requirements in [REQUIREMENTS.md](REQUIREMENTS.md) (R-BLK).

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
| a definition whose line holds no `;` (R-BLK-3, 2026-12-01) | `braces@4` | a function on one line was a block only if the line held a `;`, so `function none() {}`, `void f() {}`, `fn none() {}` and `func None() {}` were no block: not listed, not addressable by name, no identity. Python (`def f(): pass`) was already right. A line is now also a definition when what lies between its parameter list and a brace pair that ends it reads as a function header (qualifiers, a return type, `throws`, an arrow); the body's content does not matter. The same holds for a `{}` or `{ ... }` alone on the line under its signature. A line that was a block before still is. A property bound to a function (`onClose: () => {`) is now named `onClose`, not `onClose:`. The fix is in the outline, not the fold policy: these blocks have nothing to hide, so `foldRegions` without `all` and the folded views do not select them. Over the C-like, JavaScript and Python sources of this repository, Sub0Platform and simdjson (old against new, same files) 6 blocks appear, all functions with empty bodies, and none disappears. A one-line constructor with a member initialiser list and no `;` was left out; the C++ tree-sitter provider makes it a block (4.5, [DECISIONS.md](DECISIONS.md) section 12) |

**Cost, and the lesson.** The first pre-push performance gate blocked the push: against the committed baseline the D0 commits made `foldRegions C++ 1e5 lines` +90%, Python +15% and `index cold build 1e5 lines` +12.5% (an interleaved `compare` against the build before D0 reproduced it). The
cost was in how the seam was written, not in what it computes: whole-vector copies and a character walk in the block-comment pass, a `std::string` copy and an `istringstream` split per text, a `std::string` per character of a signature line. The fix was one change: the providers read
`string_view` lines (`scan::splitViews`, one `memchr` per line), the comment pass runs only on a text that contains `/*` and works on one copy of the buffer with every offset kept, the name helpers take views and the fold regions take names by move. Output stayed byte-identical (9.2 MB, the repository
and two sibling sources); against the build before D0 C++ is -34% and Python -57%. What the correctness fixes still cost is **not measured**: the generated corpus has no `/*`, so the blanking copy is never paid there (a text with a block comment pays one extra copy and one linear pass). A probe of
that case belongs in the next benchmark revision.

**Gone with `braces@5`** (2026-12-07, 4.9): the faults of the brace heuristic above are history. **Left then:** a one-line definition whose header the rule does not read is still no block unless its line holds a `;` (a Rust `where` clause with two bounds, a literal union return type, a constructor with a member initialiser list); a constructor whose member initialiser list is on its own line above a multi-line body is named after a member; `answerRead` for a SYMBOL in a brace language reads one line past the closing line; a Rust lifetime on a signature line (`fn f<'a>(x: &'a str) {`) opens a "character literal" that never closes, so that function is not found; CRLF text keeps a `
` on every line, which defeats the Allman rule (a signature line followed by a lone `{`);
multi-line decorators and the doc comments and attributes of C-like text are not yet inside the span; nested functions and classes are not nodes (outlines are flat); unnamed nodes still carry an identity (skipping them is an identity-policy change: check it against the attempt replay first);
R-BLK-4 is asserted for the probe cases, not for arbitrary text.

A block with no name breaks two rules at once: identity's second rule (same name, new signature) and `SYMBOL name` editing. A file whose blocks
vanish orphans every item anchored to it. These are the failure modes the design below must make impossible to ship unnoticed (section 6).

### 2.2 Language registration in Git replay

The default registry is described in 4.2. Snapshot candidates are the files whose path names a language with a provider, data files apart; a scoped
history read also recognises a language from the text it fetched.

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

### 4.2 Providers, chosen per file

An `OutlineProvider` is a pure, total, deterministic, linear function of a text. `Languages` is the registry: it names the language of a file and hands
the text to that language's provider.

**The path is a hint; the content decides** (owner, 2026-12-07: "extension is a hint, the files content is the truth"). Developers put C++ in `.c` files
that a C++ compiler builds, headers serve both languages behind preprocessor guards, and one HTML file holds markup, CSS, JavaScript and JSON.
`Languages::detect(path, text)` works in this order:

1. **The hint**: a whole file name, then the extension, then the `#!` interpreter.
2. **Content signs**, data keyed by the extension: a token pattern that, found in the file's code, names another language. Comments and string and
   character literals are never searched. Signs are tried in order and the first that matches wins.

   | extension | sign in the code | language |
   |---|---|---|
   | `.h` | a line starts with `@interface`, `@protocol`, `@implementation` or `@class` | objective-c |
   | `.c`, `.h` | something C cannot say: `namespace N {`, `template <`, `class N {` or `class N :`, `struct N : public B`, `static_cast<`, `a::b`, an access label, `using namespace`, `= new T`, `#include <vector>` and the other C++ standard headers | cpp |
   | `.h` | something C++ cannot say: a C++ keyword declared as a name (`int new;`, `char *class,`) | c |

   `extern "C"` is not a sign: it is how a C header stays usable from C++. A `.cpp` file has no signs, because the C++ grammar reads it either way.
3. **No hint** (no extension, or one the table does not know): the `#!` line or an editor's `-*- C++ -*-` line, then the head of the text. `<!DOCTYPE html`
   or `<html` is HTML, `<?xml` is XML, an object or array that opens with a quoted key is JSON. A file with no extension at all that has an `#include` or
   `#pragma once` line is also searched for the C++ signs; no other unknown file is, since prose and logs quote `a::b`.

A wrong move towards `cpp` costs little, since the C++ grammar reads C declarations; a missed one loses classes and namespaces. The signs therefore
require syntax C does not have. A change of language between two revisions is a change of provider and is reconciled and reported (4.6).

**Several languages in one file** (4.8). A format adds nothing to the registry to carry other languages: its provider lists `EmbeddedRegion`s, each the
bytes of a stretch (several ranges when the container interrupts it, as a quote marker does) and the word the source uses for it (a `type` or `lang`
attribute, a fence's info string). `Languages` treats a region as a small file: the word stands for an extension (`alias`, a registry's data) and the
content decides by the rules above. The region's blocks are placed inside the block that holds it, at the outer text's lines. JSON where script is
expected is JSON only when the whole body parses as JSON; a media type nothing knows is left as text; nesting stops at three levels. A format says
whether a region's blocks carry identities (a page's script does) or are only things to fold (a document's code examples). The providers of the
identity-carrying regions are part of the outline's provider name (`treesitter-html@1+treesitter-javascript@2`), so a change in any of them is
reconciled and reported.

Built: HTML (`script`, `style`), Markdown (fences, front matter). In HTML an element carries an identity when it has an `id`, is a landmark (`head`,
`body`, `header`, `nav`, `main`, `footer`) or is a script or style; every multi-line element can be folded.

**What tree-sitter gives, and what it does not** (checked against the pinned 0.27.2). The C library can parse chosen byte ranges of a text in place
(`ts_parser_set_included_ranges`) and runs queries; it applies no `injections.scm`, evaluates no query predicate and chooses no grammar. Those are the
Rust loader and highlighter; the loader's `content-regex` only breaks ties between grammars sharing an extension, and no grammar built here sets it.
Regions are therefore read from their own text with a line map rather than parsed in place: outlines are line-based, the same path serves a provider
that is not tree-sitter, and a projection over the whole text for each region would not be linear. A grammar that needs byte columns, or one grammar
reading several ranges as one program, would use the included ranges.

The core stays pure: LSP outlines (E1) come in from outside as an `Outline` value, never by the core calling a server.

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

### 4.5 Tree-sitter for every language

*Passages elsewhere in this document that compare tree-sitter with other providers, call it optional or set time limits against `braces@5` (RB-10) record the
state before this decision. The time budget is to be set again against cached or incremental parsing.*

**Decided (owner, 2026-12-03; [DECISIONS.md](DECISIONS.md) 12):** tree-sitter is the default and only outliner. It is built privately into Canvas for Python (7.10) and [CMake](GIT_SOURCE.md#squad-dogfood-and-workspace-probe). Each language is a pinned grammar and a mapping from syntax nodes to Canvas blocks, over one engine; upstream queries are reused where they cover the
kinds. Where sections 4.1 to 4.4 design hand-written providers, this replaces them.

C and C++ are outlined by it since 2026-12-07 (below). The [rollout brief](sessions/treesitter-language-rollout.md) has the order, the risks and the download approval and its licence check.

The shared engine (`treesitter_engine.hpp`) owns the parse, the cursor walk and the per-thread parser. Each language is a projection plus data: the
leading comment and import runs are a `LeadingSyntax` value, and recovery belongs to the projection of its family. Parser state is reused on each
outlining thread. A comparison with per-call parser allocation produced the same Python spans and partial flags on all 3,514 saved intact and damaged
inputs from 7.10.

**The C-family provider** (`c_family_provider.cpp`, `treesitter-c@1` and `treesitter-cpp@1`, grammars tree-sitter-c v0.24.2 and tree-sitter-cpp v0.23.4,
both MIT) is built into the blocks module and is the default for C and C++ (`.h` starts as C++, 4.2). It names
a definition by its declarator, so a constructor with a member initialiser list is named by its class and starts at its declaration line in every
layout, where `braces@5` takes the line above a lone `{` and names it after the last initialiser. Qualified names carry the enclosing namespaces and
classes (`io::Reader::Reader`); a template scope is written without its arguments (`store::Box<T>::get` reads `store::Box::get`), and a conversion
operator without its parameter list (`operator bool`). The grammar has no preprocessor, so the projection reads three shapes as macros: identifiers left
alone before a declarator (`EXPORT_API void run()`, `void STDCALL run()`) are ignored; a class keyword whose declarator is a bare identifier
(`class EXPORT_API Widget : public Base {`) has its macro overwritten with spaces and is parsed again; a conditional directive the grammar cannot place
(`#if` inside an initialiser list) is overwritten the same way, so both branches read as one text. Definitions in both branches of a valid conditional
remain separate blocks. `test_treesitter` holds the conformance cases.

**Partial** is reported only for an error that can change which blocks exist or where they end: a missing brace, an error whose text holds a brace, or
damage in a definition's header. An error inside a body, such as a macro statement with no `;`, leaves the outline complete, so the parse having an error
node and the outline being partial are separate facts ([DECISIONS.md](DECISIONS.md) section 9). Measured with one damaged line in one function per file
(the truth is the intact outline; 210 files of the private sample below with at least three multi-line functions), the share of the other functions
whose span stays right, and the files where some were lost while the outline said it was complete:

| damage | `braces@5` | tree-sitter | tree-sitter partial | lost silently |
|---|---|---|---|---|
| `call(first, [second,` | 88.05% | 93.89% | 110 of 210 | 0 |
| unclosed `"` | 88.05% | 98.91% | 34 of 210 | 2 |
| file cut mid-function | 85.62% | 100.00% | 209 of 210 | 0 |
| the function's closing `}` removed | 49.00% | 89.21% | 209 of 210 | 0 |

`braces@5` loses 12 to 142 files silently in the same arms, partly because it disagrees with the intact tree-sitter outline before any damage. No cutter
of our own is needed for C-like text: the grammar's own recovery keeps damage within the braces around it.

**Identity migration gate** (R-BLK-10, 4.6): every file indexed with C and C++ on `braces@5` and `.h` read as C, then the same bytes with the default
registry. This repository's 218 tracked C and C++ files at the switch (2026-12-07): 1,641 carried, 332 added, 191 unplaced, none retired; 99 of the
unplaced are in two files, `test_store.cpp` (79) and `outline.cpp` (20). An earlier run on the tree of 2026-12-04 (1,660 carried, 314 added, 178
unplaced) sorted every unplaced row as a `braces@5` phantom: 119 statements inside a function body (`CHECK_EQ(x, {...});`, `push_back({...})`), 43
declarations ending in `;` with a braced default, 5 lines of an initialiser list named as constructors, and 11 others (6 `constexpr` table initialisers,
and 5 methods of a calculator held in a raw-string test fixture). A bounded sample of a private monorepo (503 files, 5.3 MB, every 25th tracked C and C++ file of three source roots): 4,858 carried, 449
added, 414 unplaced, none retired; the unplaced are 287 statements inside functions, 102 initialiser lines, 12 in partial files, 2 declarations and 11
others (array initialisers, an immediately invoked lambda, code inside a raw string). The added identities are mostly the constructors `braces@5`
misnamed or missed and one-line `TEST` and lambda blocks. Reading `.h` with the C grammar left 1,263 unplaced on that sample, because C++ headers do
not parse as C, so `.h` starts as C++ (4.2).

**Cost.** One machine, GCC 15 `-O2`, one thread, two runs of the private sample: cold outline 0.011 ms median per file for `braces@5` against 0.93 ms
for tree-sitter (p95 0.12 against 15 ms, worst 1.3 against 134 to 181 ms; 16 ms against 1.7 s for all 5.3 MB); a repeated fold view of unchanged bytes,
which reuses the thread's retained tree, 0.023 against 0.135 ms median (p95 0.22 against 2.4 ms); a fold view after a one-byte edit, which parses again,
0.024 against 1.0 ms median (p95 0.23 against 17 ms). Parsing is about three quarters of the tree-sitter time. On this repository's files (2.3 MB) the
cold medians are 0.015 against 1.7 ms. Incremental reparsing is not built. The grammar objects are 3.4 MB (C++) and 0.6 MB (C) of code at `-O2`; a static
link pulls them only when the provider is referenced. The Sub0Perf rows (`C++ outliner`) time the same comparison on generated files.

**The switch** (2026-12-07). The registry maps `c` and `cpp` to the providers and `.h` to `cpp`. `braces@5` keeps serving the brace languages with no grammar yet; its C++-only paths (access sections as blocks, the namespace header continued on a `:` line) are gone. What moved: method names are qualified
(`demo::Engine::run`), constructors with an initialiser list are blocks named by their class, on one line too, and `index.outliners` records
`treesitter-cpp@1`. In the regenerated mock attempts every C and C++ block keeps its identity; the calculator attempts gain one block, the one-line
constructor `calc::Parser::Parser`, and one `added` event, and no issue or anchor moved. The benchmark byte and allocation rows grew by the longer names
(block counts are unchanged).

#### Declared and used names (owner, 2026-12-03; reviewed 2026-12-04, built 2026-12-08)

The owner's words:

> "makes out" was in reference to the "which definition" want, as the tree could give a 'over eager' result which if it can just identify that 'a call of name X
> exists' could be invaluable for api audit/integration checks

Two lists from the same parse, derived and never stored as truth (R-BLK-13 and 14):

* **Declared:** functions and types with scoped name, signature, doc comment summary and span: for summaries, and for a scratch block's card
  ([FOLDING.md](FOLDING.md) 16).
* **Used:** every identifier written that matches the name, each classed as a call, other reference (a function passed as a value, `&run`, a decorator), type
  or construction, or import and alias; an alias (`from m import run as r`, `using ns::run`) is reported as a use of the original name. Each site carries any
  qualifier or receiver text and its enclosing block, or the file for a top-level site. **Deliberately over-eager:** every `x.run()` is a use of `run`, whichever
  `run` it is. A qualified query matches the last name and drops only sites whose written qualifier contradicts it. Names compare as the language does (CMake
  command names ignore case). For API audits ("is `X` still used anywhere?") and integration checks ("what does this block need that the destination does not
  declare?").

**An answer of "none found" must be honest.** It covers only what the tree shows: a file with errors, a language with no grammar, a skipped file, calls made by a
macro, a string, reflection or a function pointer can all hide a use. The answer names the files not read reliably, and the limits are stated with it.
Resolving a name to its definition is not part of this; a compiler index could be a later provider.

**As built.** `names.hpp` (`declarationsOf`, `usesOf`) over `OutlineProvider::names`, a second walk of the tree in the engine that finds name nodes, comments
and docstrings; embedded languages are read too. There is no cache: a file that does not hold the name is not parsed, so a query over a scope costs one
parse (two walks) per file that does, linear in those files. A use's class is decided by the node kinds around it, so an unusual construct may be reported
as a `reference` where it is a call or a type; it is still reported. Not done: a query for one block alone, and replacing the text scans that did this job
(`suspects` in `layer_text.cpp`, which also weighs string literals, and `callAt` in Sub0Squad's `contract.cpp`).

### 4.6 What a change of provider does to identity

A provider switch can change both names and spans. A snapshot reports the sorted provider versions in use by the index, for example
`index.outliners: {"cpp": ["braces@5"]}`. An array can contain more than one version while a caller reindexes files after a registry change.

An index rechecks a path when its registry changes even if its contents have the same hash. On identical contents it first pairs matching declarations by
line and signature, then reconciles overlapping blocks by signature, name and body. The per-file reconciliation report records the turn, old and new providers,
carried IDs, new IDs and unplaced IDs. Unplaced identities have no live span and remain eligible to return in the same file without a retirement or merge event. When
the bytes change in the same update (an edit that moves a file to another language, or the first edit after an upgrade), a declaration line that is one block's
on each side pairs them, an unmatched block whose declaration line no new block has is held unplaced too, and the rest follow the ordinary retirement or
merge rules and write those events.

Name lookup uses the provider's exact qualified and local names. Literal punctuation in a heading, command or declaration remains part of that name.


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
  inside a block is left to the block; one the grammar reads as part of a string or comment is text. The block
  index, fold views and claims do not use regions yet, and the Markdown `<!-- block: -->` form is not read.
* **`all` stops being a caller's flag.** "Worth folding" (bodies of three lines or more) is a fold policy of the view; "addressable by name" is every
  node of the outline. `SYMBOL name` and identities use the outline; folded views apply the caller's fold policy on top. `foldRegions(text, python,
  all)` remains as a compatibility wrapper (Sub0Squad), and new code asks for the outline and a view separately.

R-BLK-11 and R-BLK-12 (REQUIREMENTS.md) state this as checks: the same text gives the same outline and the same identities whatever view is asked for,
and no view request changes the document or its history.

### 4.8 One file, several languages; and discovery that arrives in pieces (owner, 2026-12-01; mixed languages built as 4.2 says, discovery in pieces not built)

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

### 4.9 The other brace languages (2026-12-07)

TypeScript, TSX, Go, Rust, Java, C#, Kotlin, Swift and Objective-C are outlined by their grammars and `braces@5` is gone: no built-in reader of code is
hand-written. TypeScript and TSX are JavaScript's projection over their own grammars (`.tsx` is the language `tsx`). The other seven share one projection
(`declared_provider.cpp`), each a table of the syntax nodes that matter and a rule for names. A function with a body is an identity block; types, namespaces,
members and declarations without a body are fold targets only.

Names are written as the language writes them (R-BLK-17): `Parser.Term` (a Go receiver), `m::S::fmt` (Rust, an `impl` named by its type), `N.M.C.~C` and
`operator+` (C#), `C.Companion.make` (Kotlin), `Foo.bar:baz:` (an Objective-C selector). Java and Kotlin packages do not qualify; C# namespaces do. Rust and
TypeScript attributes and decorators written before a declaration are inside its span.

**Identity migration gate** (R-BLK-10), each file indexed with `braces@5` and then the default registry, over the sources that come with the pinned grammars
and runtime (so mostly bindings and highlight tests, not large applications):

| language | files | KiB | carried | added | unplaced | retired | partial |
|---|---|---|---|---|---|---|---|
| TypeScript | 27 | 570 | 545 | 251 | 14 | 0 | 0 |
| Rust | 152 | 2295 | 1571 | 418 | 234 | 0 | 1 |
| Go | 39 | 212 | 320 | 0 | 0 | 0 | 0 |
| C# | 7 | 47 | 11 | 5 | 5 | 0 | 0 |
| Swift | 45 | 53 | 73 | 3 | 5 | 0 | 3 |
| Java | 3 | 3 | 9 | 0 | 0 | 0 | 0 |

The unplaced rows sampled are blocks `braces@5` made from statements and calls (`Some(`, `.map(`, `push({`, `Do(async () => { })`), and one Swift computed
property. Kotlin and Objective-C had no source to measure. **Cost** (one run, GCC 15 `-O2`): 0.1 to 0.5 ms per KiB, 40 to 250 times `braces@5`. The
grammar objects add about 22 MB of code (C# and Objective-C 5 MB each, Swift and Kotlin 3.5 MB, TypeScript and TSX 1.4 MB each); the default registry
references every one, so a static link takes them all.

**Limits.** Kotlin's grammar needs a line break before the `}` that closes a type body, so `class C { val x = 1 }` on one line reads as damaged. An `.mm`
file is read by the Objective-C grammar, which does not read C++. A property with accessor bodies (C#, Swift, Kotlin) is a fold target, not a block. Blocks are
whole lines, so of two functions that share a line only the first is a block.

### 4.10 Shells and data files (2026-12-07)

Bash (`.sh`, `.bash`, a `sh` or `bash` interpreter) and PowerShell (`.ps1`, `.psm1`, `.psd1`, `pwsh`): functions and class methods are identity blocks
(`Box.Open`); classes and control blocks of three lines or more only fold, and a control block opens no scope, as in CMake (`shell_providers.cpp`).

YAML, TOML and XML have no identity blocks, as JSON: what spans more than one line under a name folds, and none of them is a snapshot candidate. YAML folds
a mapping key with a block value, and a list entry that has a `name` or `id`, by that value (a workflow's steps). TOML folds tables, by their header, and
multi-line values. XML folds every element below the root, by its `id` or `name` attribute and else its tag. Which data nodes should ever carry identity is
the document's policy (4.7) and is not set. The same readers serve Markdown fences and front matter.

The grammar objects are about 2.5 MB at `-O2` (Bash 1.3 MB, PowerShell 0.9 MB). No identities existed for these files, so there was nothing to migrate.
`zsh` and other shells are not read.

**Upstream limits found by review.** The YAML grammar overran its saved state at about 250 levels of nesting and crashed; the build corrects its check
(`treesitter/CMakeLists.txt`). The XML grammar cannot save more than about 1 KB of open tag names, past which the whole file is damaged and nothing folds.
The Swift grammar takes cubic time on unclosed block comment openers on one line (800 of them took 7 s).

## 5. Order of work

1. **D0, the seam** (no new dependency): `OutlineNode`, `Outline`, `OutlineProvider`, `Languages`; today's heuristics as `braces@1` and `indent@1`;
   every internal caller passes a path; `foldRegions` becomes a wrapper; byte-identical output on every existing test and on the attempt replay. Then
   fix the measured faults of section 2 inside the heuristic providers (block comments, generic names, arrow functions, Go receivers, decorators),
   each with a conformance case. Built: section 2.1.
2. **D1, the conformance corpus**: `fixtures/languages/<language>/*.{ext}` with a hand-checked `outline.json` each (R-BLK-7), for C++, C, Python,
   JavaScript, TypeScript, Rust, Go, Java, C#, JSON, YAML, XML, Markdown, CMake. Any provider runs against it; a provider is adopted for a language
   only when it scores at least as well as the one it replaces.
3. **D2, data formats and declarative definitions**: the dedicated providers of 4.4 and the definition reader of 4.3.
4. **D3, Tree-sitter** (4.5): every language, one change each, C++ first; D1's corpus is its conformance check.
5. **D4, regions and incremental discovery** (4.8; later, after the store phase): embedded-language regions in HTML first (script, style, inline
   attributes), the per-region skeleton placeholder, then the prioritised discovery queue with `pending`, `partial` and `complete` states.

D0 should land **before S1 and G1** build further on `foldRegions`: both replay many files and would carry today's faults into history.

## 6. Requirements (summarised; REQUIREMENTS.md, R-BLK, is the list)

Every provider, whatever its technique: deterministic; total (any input, never throws; `partial` on errors); linear; nodes nest (a child inside its
parent, siblings disjoint, spans within the file); a node that carries an identity has a name; strings and comments never open a block; names stable
under body edits; decorators and doc comments inside the span. The conformance corpus checks all of these per language, so swapping a provider is a
measured, test-gated change, not a hope.

## 7. Robust structure: options and a shootout (2026-12-03; decision and implementation in 7.10)

**Decided since (2026-12-03, [DECISIONS.md](DECISIONS.md) 12):** Python takes the tree-sitter provider of 7.10. The options, scores, slices and owner
decisions of 7.1 to 7.9 are the record of how it was chosen; our own lexical layer (option G) is not being built.

Python first. The faults belong to the technique, so the brace languages have the same class of fault. Unmarked claims were checked by reading the code
at `5bbcb7c`. Claims marked *inferred* need measuring before anyone relies on them.

### 7.1 The problem, measured

A scratch probe ran `indent@3` against CPython 3.14.5 `ast` as truth. The corpus was 720 standard-library files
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

### 7.6 Decision

The lexical-layer proposal and its implementation slices were superseded by the tree-sitter recovery results in 7.10. Sections 7.1–7.5 record the evidence used
to evaluate that proposal. Section 7.9 records the results without recovery.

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

### 7.10 Half-written files: recovery around tree-sitter (2026-12-03)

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

**Default provider.** The blocks module privately builds tree-sitter v0.27.2 and tree-sitter-python v0.25.0 from
`treesitter/`, which ships both MIT notices. `test_treesitter` goes through the same registry as callers. Source syntax and marker damage have separate flags.
Python fold targets include leading comments and imports as well as class and nested declaration targets.

The span changes are deliberate. Python bodies start after multiline signatures. Decorator lines, including multiline decorators and intervening blanks, are part of
the declaration. A class starts at its first decorator. Names preserve non-ASCII identifiers. Identity fixtures that depend on these boundaries change with the
provider version. C++ keeps its brace provider.

When recovery cannot repair a piece, or the input is larger than 256 KiB, the Python provider bounds recognizable definitions by indentation. In damaged source,
a cut at the start of a declaration can still mistake text inside a later string for source. The recovery of damage at multiple sites, incremental reparsing,
memory use and WebAssembly remain unmeasured.

**Local recovery comparison.** Repeated all six single-site mutations against the previous optional provider and the default provider on 502 CPython 3.14.4
standard-library files with eligible multiline functions. Sorted paths, excluded test and site-package directories, used seed 2603, and measured the unchanged
start/end pairs from the intact outline (the intact outline agreed with AST on 14,089 of 14,116 outermost functions). Both providers preserved all 13,614
eligible pairs in each non-truncating arm and all 6,677 eligible pairs before truncation. Corpus SHA-256 over each relative path and normalized source separated
by NUL is `52c9fd6adcb780eae01ec3cdd956e7bd76ada005f3de984f512dcfceda3a3907`. This is a paired comparison on this installation. The original 571-file
measurement used a different Python release and an uncommitted harness.
