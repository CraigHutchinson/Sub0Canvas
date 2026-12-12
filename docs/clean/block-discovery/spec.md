# Specification: block discovery

Marks: `[built: T]` is built and shown by test T (keyed below); `[built, no test]` is built (the code enforces it) but no test was seen that fails without it; `[planned]` is not built.
Test attributions were checked against assertions, not titles.

Test key (all under the repository root):
**T1** `lib/tests/test_blocks.cpp` · **T2** `lib/tests/test_treesitter.cpp` · **T3** the name table of `lib/tests/test_folding.cpp` · **T4** `lib/tests/test_block_index.cpp` ·
**T5** `lib/tests/test_git_source.cpp` · **T6** `lib/tests/test_revision_index.cpp` · **T7** `test/snapshot.test.js` · **T8** `test/names-cli.test.js` · **T9** `lib/tests/test_workspace_browse.cpp`

## 1. Vocabulary

* **Outline**: what one file holds, as a tree of **nodes**, plus the language, the **provider** that read it, and how well it was read.
* **Node**: `kind`, `name`, `qualifiedName`, `signature`, inclusive 1-based lines, body range, children and `wholeLines` (certified edit boundaries; [CLI contract](../../CLI.md)).
* **Provider**: the reader of one language, named with a version (`treesitter-cpp@2`).
* **Registry** (`Languages`): chooses a file's language and its provider. `defaultLanguages()` is the built-in one.
* **Blocks** and **fold targets**: the two details of an outline. Blocks are what carries identity; fold targets are what a view can close.
* **Embedded region**: a stretch of a file written in another language.
* **Identity policy**: which kinds of block carry identity, and how deep, per language.

## 2. The outline contract

* **S1** An outline is a pure function of the text, the language and the provider version: the same input gives the same result, whatever was read before. [built: T1, T2]
* **S2** Any text gives an outline; a provider never throws. [built: T1 (every prefix of the samples and 300 noise texts), T2]
* **S3** Siblings are in file order and disjoint, a child lies inside its parent, spans lie inside the file, and the name line and body lie inside the span. [built: T1]
* **S4** No built-in provider makes a block with an empty name, of damaged text either. [built: T2]
* **S5** A brace, keyword or marker inside a string or comment never opens or closes a block of an intact file. [built: T1, T2] In a damaged Python file, recovery may read a declaration written inside a later string. [built, no test]
* **S6** Asking for fold targets never changes which function blocks exist or their lines. [built: T2, over damaged variants of eight languages]
* **S7** `partial` says the provider recovered from damaged source. `markerPartial` says region markers are wrong. They are independent. [built: T2]
* **S8** `support` is `tree` when a grammar read the file, `legacy` when a provider calls itself hand-written, `none` when nothing read it. A file with embedded regions reports the weakest. An outline with no nodes may be fully read. [built: T1 for `tree` and `none`; `legacy` and "weakest" built, no test]
* **S9** A text with no provider gives no nodes and `support` `none`. [built: T1]
* **S10** A node's `separator` is what its language writes between the scopes of `qualifiedName`: `::` (C++, Rust), `.` (most others), empty where there are no scopes. [built: T3]

## 3. Detecting the language

`Languages::detect(path, text)`. **The path is a hint; the content decides.**

* **S11** The order is: a whole file name (the registry's own, then `CMakeLists.txt`), the extension (the registry's own, then built in), and only without either a `#!` interpreter. [built: T1, T2]
* **S12** Extensions match case-sensitively and need a stem: `.py` alone is a hidden file, not Python. [built: T1]
* **S13** Interpreters: `python` (any version digits, also through `env`), `node`, `sh` and `bash`, `pwsh`, then the registry's own; any other gives no language. [built: T1, T2]
* **S14** A **content sign** for the extension can name another language. Comments and string and character literals are never searched; the first sign that matches wins; a registry's own signs are tried before the built-in ones. [built: T1]
* **S15** Built-in signs: `.h` with an Objective-C `@interface`-style line is `objective-c`; `.c` or `.h` with syntax C cannot say (`namespace`, `class`, `template <`, `::`, C++ casts, a C++ standard include and the like) is `cpp`; `.h` that declares a C++ keyword as a name is `c`. `extern "C"` is not a sign. `.h` otherwise stays `cpp`. [built: T1]
* **S16** With no hint, in order: an editor's C++ mode line; a `<!DOCTYPE html`, `<html` or `<?xml` opening; an object or array opening with a quoted key (`json`). Only a file with no extension that also has an `#include` or `#pragma` line is searched for C++ signs; anything else stays unknown. [built: T1, except the `<?xml` and mode-line-with-`mode:` forms: built, no test]
* **S17** A leading byte order mark is ignored. [built: T1]
* **S18** A sign of more than eight items never matches. [built: T1]

The extension table is `kBuiltinExtensions` in `lib/src/blocks.cpp`; section 5 lists the languages.

## 4. Several languages in one file

* **S19** A provider reports regions as byte ranges and the word the source uses (a `type` or `lang` attribute, a fence's info string). Several ranges make one region when the container interrupts it. [built: T1]
* **S20** A region's language comes from its word (an alias, else read as an extension) and its content, by the rules of section 3. Where script is expected, the body is `json` only if all of it parses as JSON. An unknown media type is left unread. [built: T1]
* **S21** A region's nodes are placed inside the node that holds it, with the outer file's lines. [built: T1] A node that would overlap a sibling is dropped. [built: `test_treesitter` (two scripts sharing a line)]
* **S22** Regions nest to three levels. [built: `test_treesitter` (fences nested three and four deep)]
* **S23** A provider says whether a region's nodes are blocks. HTML scripts and styles are; Markdown fences and front matter are fold targets only. [built: T1]
* **S24** The outline's provider name appends the readers of its identity-carrying regions, so a change in any of them is visible: `notebook@1+treesitter-cpp@2+treesitter-python@4`. [built: T1]

## 5. Languages

Every built-in provider is a Tree-sitter grammar. [built: T1, T2] "Blocks" is what carries identity by default; "may add" is what a policy can add (section 7).

| language (extensions) | provider | blocks by default | may add |
|---|---|---|---|
| `python` (`.py`) | `treesitter-python@4` | `function` | `class` |
| `c` (`.c`), `cpp` (`.cpp`, `.cc`, `.h`, `.hpp` and others), `cuda` (`.cu`, `.cuh`; the C++ provider) | `treesitter-c@2`, `treesitter-cpp@2` | `function` | `class`, `enum`, `interface`, `namespace`, `struct`, `union` |
| `javascript` (`.js`, `.mjs`, `.cjs`, `.jsx`), `typescript` (`.ts`, `.mts`, `.cts`), `tsx` | `treesitter-javascript@2`, `treesitter-typescript@1`, `treesitter-tsx@1` | `function`, `method` | containers |
| `go`, `rust`, `java`, `csharp`, `kotlin`, `swift`, `objective-c` (`.m`, `.mm`) | `treesitter-<language>@1` (`treesitter-objc@1`) | `function`, `method` | containers |
| `cmake` (`.cmake`, `CMakeLists.txt`) | `treesitter-cmake@3` | `function` (functions and macros) | none |
| `bash` (`.sh`, `.bash`) | `treesitter-bash@1` | `function` | none |
| `powershell` (`.ps1`, `.psm1`, `.psd1`) | `treesitter-powershell@1` | `function`, `method` | `class` |
| `html` (`.html`, `.htm`, `.xhtml`) | `treesitter-html@1` | `element`: with an `id`, a landmark (`head`, `body`, `header`, `nav`, `main`, `footer`), or a script or style | none |
| `css` | `treesitter-css@1` | `namespace`, `rule` | none |
| `markdown` (`.md`, `.markdown`) | `treesitter-markdown@2` | `heading`, each running to the next heading | none |
| `json`, `yaml` (`.yaml`, `.yml`), `toml` | `treesitter-<language>@1` | none | `property` |
| `xml` (`.xml`, `.svg`, `.csproj` and others) | `treesitter-xml@1` | none | `element` |

* **S25** "Containers" are the named types and scopes a provider declares; `OutlineProvider::identityKinds()` returns the exact lists. [built: T1]

### 5.1 What each reader does

* **S26 Python.** There is no `method` kind: a method is a `function` with a qualified name. A `def` nested inside a function belongs to it and is a fold target only. Decorators, blank lines between them and a signature over several lines are inside the span. A decorator or attribute written above a declaration is inside its block in every language that has them (C++, Java, C#, Kotlin, Swift, TypeScript, Rust, Python). [built: T2; the others: `test_treesitter` (R-BLK-6 cases; C and C++ are tested through C++ only). Rust, TypeScript and Python read them from sibling nodes in code of their own; in the rest the grammar puts them inside the declaration, so removing a mapping cannot fail those cases]
* **S27 Python recovery.** A damaged file keeps the spans of its undamaged functions and reports `partial`; the declaration being typed keeps its block. [built: T2] Recovery runs only up to 256 KiB; beyond it, definitions are bounded by indentation. [built: `test_treesitter` (the same damaged text read both ways)]
* **S28 C and C++.** A definition is named by its declarator and its enclosing scopes (`io::Reader::Reader`); template arguments are left out of scopes. An assigned lambda is a block; `TEST(Suite,Name)` is named by the whole call. Export macros before a class or a declarator, and directives the grammar cannot place, are read past. Definitions in both branches of a conditional are separate blocks. [built: T2]
* **S29 C and C++ damage.** `partial` is reported only where an error can change which blocks exist or end: a missing or stray brace, or damage in a definition's header. An error inside a body leaves the outline complete. [built: T2]
* **S30 JavaScript family.** A function takes its name from the variable, property or assignment holding it; a callback of a call that opens with a string is named `test(adds)`. [built: T2, T3]
* **S31 Declared languages** (Go, Rust, Java, C#, Kotlin, Swift, Objective-C). Only a function with a body is a block; types, members and bodiless declarations are fold targets. A Go receiver and a Rust `impl` qualify the name; an Objective-C method is named by its selector. C# namespaces qualify a name; Java and Kotlin packages do not. A property with accessor bodies is a fold target. [built: T2; accessor bodies: `test_treesitter` (no line of code implements it: a property has no body of the kind a block needs, so the test shows the outcome, and removing a mapping cannot fail it)]
* **S32 CMake.** Function and macro definitions are blocks. Commands over three lines or more, and control blocks, are fold targets (`add_library(core)`, `CPMAddPackage(Name)`). [built: T2, T3]
* **S33 Shells.** Functions (and PowerShell class methods) are blocks; control blocks of three lines or more only fold. [built: T2]
* **S34 Data.** JSON, YAML, TOML and XML give fold targets for what spans more than one line under a name. A YAML list item takes its `name` or `id`; an XML element below the root takes `id` or `name`, else its tag. [built: T2]
* **S35 Markdown.** A heading in a quote or a list is not a block. An unclosed fence reports `partial`. [built: `test_treesitter` (quoted and listed headings, open fence)]
* **S36** Two functions that share a line give one block, the first. [built: T2]
* **S37** Fold targets add named containers, access sections, declarations, and a leading licence comment and import run (`#header`, `#includes`, `#imports`, `#docstring`). [built: T1, T2]

## 6. Region markers

Asked for with `nestInMarkerRegions(outline, text, path)` or `markerOutline(path, text)`; a provider's own outline never has them. [built: T1]

* **S38** Forms, each on its own line: `//#region`, `/* #region */`, `<!-- #region -->`, `#pragma region`, `#region`, and in Python `# region`; closed by the matching `endregion`. The name is the first word; the rest describes. [built: T1]
* **S39** A marker becomes a `region` node, nested as written, holding the nodes wholly inside it. [built: T1]
* **S40** A marker inside a string or comment is text. [built: T1, T2]
* **S41** An unnamed, repeated, mismatched, unclosed or stray marker, or a dotted name that disagrees with its position, sets `markerPartial`. [built: T1]
* **S42** A marker inside a block is left to the block. [built: `test_treesitter` (a region and an unpaired marker inside a function)]

## 7. Identity policy

Which nodes carry identity is **one setting of the document**, never a caller's choice.

### 7.1 The configuration file

* **S43** The setting is `identity` in the committed `.sub0canvas/config.json`: per language, a list of kinds, or an object with `kinds`, `depth`, `docComments` or any of them. [built: T4, T7]

```json
{"identity": {"python": ["class", "function"], "yaml": {"kinds": ["property"], "depth": 2}, "rust": {"docComments": "outside"}}}
```

* **S44** A language not named keeps its defaults. An empty list gives its files no identities. [built: T1, T4]
* **S45** `depth` is at least 1; without it there is no limit. A node's level is one more than the named nodes around it whose kinds the provider offers, carried or not, so choosing kinds does not move a level. An embedded region counts from its own start. [built: T4, except the region count: built, no test]
* **S46** Refused, naming the fault: a language that declares no kinds, a kind its provider does not offer, a depth below 1, a `docComments` that is not `inside` or `outside`, an unknown member of the object form, a value of the wrong type. [built: T1, T4]
* **S47** A blank file holds no settings. Other text that is not a JSON object is an error, never "no policy". [built: T7 for the error; the blank case: `test_browse_query` (blank and non-object texts)]
* **S48** A data node carried by a policy is named by its path (`jobs/build`). [built: T1]
* **S49** A region is read under the policy of its own language. [built: T1, T4]
* **S50** With an empty policy, `identityOutline(path, text, {})` equals `outline(path, text)`. [built: T1]

### 7.2 Which revision's setting applies

| reader | setting used | an unusable setting |
|---|---|---|
| `snapshot` | each commit's, and the working tree's with `--worktree` | fails at the last turn; at an earlier commit, says "the policy before it stays" and goes on |
| `history` | each commit's, along the replay, whatever paths were asked | fails when the asked revision's is unusable; else keeps the one before |
| `review` | each commit's, along the replay | keeps the one before |
| browse session | the revision shown; for a working tree, the file there | no policy |
| embedding library | what the caller sets (`RevisionIndex::Options::identity`, `policyPath` with `readPolicy`, `BlockIndex::setIdentityPolicy`) | refused with the reason; the previous one stays |

* **S51** `snapshot` follows the setting of each commit. [built: T7]
* **S52** A replay follows the setting each commit wrote, though no commit of the asked paths changed with it. [built: T5, T6]
* **S53** A browse session follows the setting of what it shows. [built: T5]
* **S54** A file with no blocks by default is read into a snapshot only when the policy takes its language in. [built: T7] A snapshot chooses its files by path, so a language only the content shows is not taken in; a scoped history read also recognises it from the text. [built: `test/snapshot.test.js` ("block discovery S54")] The committed `.sub0canvas/config.json` may set `snapshot.contentLanguages`: `off` (the default) or `extensionless`, which also reads the files whose name has no extension, and a turn that sets it is where such files first appear; any other value is an error of the setting, handled as an unusable policy is (section 7.2). Further modes may be added. [built: `test/snapshot.test.js` (same test), `test_browse_query` (the parsed values)]

The `history` row of the "unusable" column is `[built: test/history.test.js ("block discovery 7.2")]`. `review` reads the policy through the same function (`followCommittedPolicy`), and its own run is tested too. [built: `test/history.test.js` ("review: a commit whose policy cannot be used")]

### 7.3 What a change of setting does

* **S55** Naming the defaults is no change. [built: T4]
* **S56** A block of a kind still carried keeps its id; a kind added is born, or comes back with the id it had. [built: T4]
* **S57** A block the new setting drops is **held unplaced**, not retired: its items are not orphaned, and a viewer shows them at their line. [built: T4, T7]
* **S58** A held id returns only for its own declaration, in file order among identical ones, never for a similar body. It is retired once that declaration is no longer written in its file; written elsewhere, it comes back when the kind is carried again. [built: T4]
* **S58a** A block that an edit, not a change of setting, moves below the depth limit is retired, as a removed one is. [built: T4]
* **S59** A change is reported per file as a reconciliation with `identityFrom`, `identityTo`, and `identityDepthFrom`, `identityDepthTo` when a limit changed, and `identityDocComments` (the language and `inside` or `outside`) when that setting changed. `index.identity`, `index.identityDepth` and `index.identityDocComments` (the languages set to `outside`) appear in a snapshot only when set. [built: T4, T7; the two index fields' absence: built, no test]

## 8. Declared and used names

`declarationsOf(path, text)`, `usesOf(path, text, name)`; the commands `sub0canvas declared` and `uses`. Read from the tree on each call, never stored.

* **S60** Declarations are functions and types with scoped name, signature, span and the first line of their doc comment or docstring, embedded languages included. A Rust `impl` and a Swift `extension` use a type rather than declare it. [built: T2, T8]
* **S61** A use is each written occurrence in code, classed `call`, `reference`, `type` or `import`, with its qualifier and enclosing declaration. Comments and plain string text are not code; interpolations, macro bodies and HTML event handlers are. A declaration of the name is not a use. [built: T2, T8]
* **S62** It errs towards reporting and never says which definition is meant. A qualified query matches the last part and drops only uses whose written `::` scope contradicts the rest. CMake and PowerShell names compare without case. A call made by a macro, a string, reflection or a function pointer is not seen, nor an operator applied as a symbol (`a + b` for `operator+`). [built: T2, T8; the operator symbol: `test_treesitter` (an outcome of reading calls from the tree, with no code of its own)]
* **S63** Where a file could hide a use (damage, no grammar, an unread region) the answer says so. [built: T2, T8]

## 9. Providers of a consumer

* **S64** `add(language, provider, priority)` registers; the highest priority wins, the first added breaks a tie; a built-in is used when no added entry has a priority above 0. [built: T1]
* **S65** `detects`, `sign` and `alias` register how a language is recognised. A registry that starts empty knows only what it is told; a copy of `defaultLanguages()` keeps the built-ins. [built: T1]
* **S66** A provider is pure, total, deterministic and linear, and changes its version whenever its output for some text changes. [built, no test: a duty on the author]
* **S67** A provider that declares no identity kinds cannot be configured: all its blocks carry identity. [built, no test]

## 10. Other reading

* **S68** `cmakeCpmDeclarations(text)` gives each complete `CPMAddPackage` call with its lines, name and requested ref; dynamic arguments leave them empty. Comments and bracket strings are not calls. [built: T9]

* **S69** A coverage report counts the files of a scope that no tree-sitter grammar reads, in rows keyed by language, extension, provider and support (`none` or `legacy`); a file a grammar reads is no row. [built: `lib/tests/test_query.cpp` (R-BLK-16 case)]
* **S70** A row's `extension` is set only where the language is unknown: the text from the last dot of the file name, empty when the name has no dot or starts with it. [built: `test/coverage-cli.test.js` (`.zig`, `.lua`, no extension); a dotfile: built, no test]
* **S71** Rows come in the order of their key and carry whole file counts, so the same files give the same report however they were read. [built: `test/coverage-cli.test.js` (`.lua` before `.zig`), `lib/tests/test_query.cpp`]
* **S72** `sub0canvas coverage` prints one line per row and `N of M files are read by no tree-sitter grammar`; `--json` gives `{files, coverage}` with `files` the count of all the files of the scope, read or not, and `coverage` the rows as `{language, extension?, provider, support, files}`. A snapshot and a query carry the same rows. [built: `test/coverage-cli.test.js`, `lib/tests/test_query.cpp`; the viewers showing them: built, no test of its own]
* **S73** The comment lines directly above a declaration (and its decorators or attributes) are part of its block: each on lines of its own, with no blank line between a comment and the next, and none ending a line of earlier code. A region marker is no doc comment. The span grows, so `first` moves up; the signature line, the body and every id keep their place. [built: `test_treesitter` (R-BLK-6 cases, including a trailing comment, a block comment of several lines, a blank line and a marker); the C, Java, C#, Kotlin, Swift, TypeScript, Rust and Python readers share one rule for the grammar languages, and Python reads it from lines] `docComments: outside` for a language (`identity.<language>.docComments`, default `inside`) leaves those comment lines out of its spans: `first` is the first line of an attribute or decorator, else the signature; decorators stay inside, and only comments that start their own lines move, so a comment on the signature's line stays. The setting moves spans and never an id, and a change of it is a change of policy with a reconciliation (S59). [built: `test_treesitter` (the outside cases per language and a language not named), `test_block_index` (read, written back, a change of policy keeps ids), `test/snapshot.test.js` ("block discovery S73")]

## 11. Limits

| limit | value |
|---|---|
| embedding depth | 3 |
| items in a content sign | 8 |
| Python recovery | 256 KiB |
| text the engine will parse | under 2 GiB; larger is `partial` |
| fold-target parse retained per thread | one, texts to 256 KiB |
| Kotlin type body | the grammar needs a line break before its `}`; `class C { val x = 1 }` reads as damaged [built: `test_treesitter` (section 11 limits)] |
| `.mm` files | read by the Objective-C grammar, which does not read C++ [built: `test_treesitter` (section 11 limits)] |
| XML open tag names | about 1 KB, past which the file is damaged and nothing folds (grammar limit) [built: `test_treesitter` (section 11 limits)] |

## 12. Not provided

Incremental reparsing or a content-keyed cache; discovery that arrives in pieces; running a grammar's own queries (`injections.scm`); resolving a name to its definition; readers for languages not in section 5; outlining in the WebAssembly reader; `zsh`; inline `style=` and `on*=` attributes, tagged template literals and single-file component formats as regions. [planned or out of scope; see [plan.md](plan.md)]

## Requirements

Which rules meet each need of [REQUIREMENTS.md](../../REQUIREMENTS.md); `open` names what is not met. Checked by `tools/trace/`.

| requirement | rules | open |
|---|---|---|
| R-BLK-1 | S1, S2, S7 |  |
| R-BLK-2 |  | plan P3: no linearity rule or test |
| R-BLK-3 | S3, S39 |  |
| R-BLK-4 | S4 |  |
| R-BLK-5 | S5, S40 | a damaged Python file may read inside a later string |
| R-BLK-6 | S26, S73 |  |
| R-BLK-7 |  | plan P1 |
| R-BLK-8 | S11 to S24 |  |
| R-BLK-9 | S48 | plan P10 |
| R-BLK-11 | S1, S6 |  |
| R-BLK-12 | S43 to S59 |  |
| R-BLK-13 | S60 | plan P5 |
| R-BLK-14 | S61 to S63 | plan P5 |
| R-BLK-15 | S8 |  |
| R-BLK-16 | S69 to S72 |  |
| R-BLK-17 | S10 |  |
