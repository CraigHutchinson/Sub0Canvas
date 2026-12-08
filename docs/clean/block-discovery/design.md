# Design: block discovery

## Parts

| part | does | does not |
|---|---|---|
| `blocks.cpp` (the registry) | detects the language, picks the provider, reads embedded regions, applies the identity policy's selection | parse anything itself; read files |
| `content_signs.hpp` | matches token patterns in code, skipping comments and literals | decide which language a file starts as |
| `treesitter_engine.hpp` | owns the parser per thread, the walk, the retained parse, line and quoted-range helpers | know any language |
| `*_provider.cpp`, `shell_providers.cpp`, `document_providers.cpp` | map one grammar's nodes to Canvas nodes, names and spans; recover from damage where the language needs it | choose languages or identities |
| `outline_targets.hpp` | merges fold targets with blocks without changing the blocks | |
| `markers.cpp` | lays `#region` markers over an outline | change a provider's outline unasked |
| `names.cpp` | declarations and name uses, from the same grammars | resolve a name to its definition |
| `treesitter/` | pins, builds and gives notices for the runtime and grammars | expose Tree-sitter outside the module |
| `app/document_config.cpp` | reads `.sub0canvas/config.json` at a revision and validates the setting | decide what a change does to ids |

Flow: `(path, text)` → `detect` → provider → outline → embedded regions read recursively → (identity) selection by policy, or (view) fold targets and markers.

## Decisions

**D1. One mechanism: Tree-sitter for every language, with each language as data.** Real trees give names, kinds and nesting, and recover from errors. Against: generated C grows the binary (tens of MB for all grammars at `-O2`) and parsing costs far more than line scanning. Rejected: hand-written line scanners per family (cheap and fast, but wrong on comments, generics and layouts, and silent about it); a declarative definition format for the long tail; language servers (a process and I/O in a pure core). A language that falls short is improved, not given a second mechanism.

**D2. The path is a hint, the content decides.** C++ lives in `.c` files and headers serve both languages. Signs require syntax the other language cannot write, because a wrong move to C++ costs little (it reads C) and a missed one loses classes. Rejected: extension only; a statistical classifier (not deterministic enough to hang identities on).

**D3. Regions are read from their own text with a line map.** Outlines are line-based, the same path serves a provider that is not Tree-sitter, and reading the whole file once per region would not be linear. Rejected: parsing byte ranges in place; the grammars' injection queries (the C runtime does not apply them).

**D4. `partial` means "blocks may be wrong", not "the tree has an error".** In C and C++ an unexpanded macro puts error nodes inside bodies of good files; reporting each would make the flag useless.

**D5. Recovery for Python is ours, around an unmodified runtime.** An unclosed `"""` is closed by the next docstring, which is a correct reading of damaged text that no runtime change can undo; the caller knows that declarations start lines. So the text is cut where declarations start and each piece parsed alone, only when the parse already has an error. Rejected: patching the grammar's scanner (changes valid files); keeping the last good outline (two sources of spans).

**D6. What carries identity is the document's setting; what is folded is the caller's.** Two readers must see one set of ids. So the setting lives in a committed file, read per revision, and no command-line flag or request can change it. Rejected: a flag or store record (two readers could hold two identity spaces).

**D7. A kind the setting drops is held, not retired.** Narrowing and widening gives the same ids and no item is orphaned by an edit to a config file. Against: held ids accumulate. Rejected: retire them.

**D8. Depth is counted over offered kinds, carried or not.** Otherwise changing the list of kinds would also move blocks across the limit. Unlimited by default, so the limit can be tuned when a large data file needs it.

**D9. Used names err towards reporting.** "A call of `x` exists" is useful for audits even without knowing which `x`; claiming to know which would need a compiler. Every answer says what it could not read.

## Costs and limits worth knowing

Measured on one machine, GCC `-O2`, one thread, so read them as orders of magnitude:

* A full fold parse of C++ is about 0.25 to 0.3 ms per KiB (60 KiB: 18 ms; the same text again from the retained parse: 5 ms). The brace languages: 0.1 to 0.5 ms per KiB.
* A damaged Python file costs about 6 ms on average to recover.
* Detection scans the whole of a `.c` or `.h` file for signs, about 3.6 us per KiB, on each outline.
* The grammar objects are the bulk of the library's code size, and the default registry references every one, so a static link takes them all.

## Upstream faults guarded against

* The YAML grammar overran its saved state at about 250 levels of nesting. The build compiles a corrected copy of its scanner and **fails if the upstream text changes**, so a version bump is looked at.
* The Swift grammar takes cubic time on unclosed comment openers ending a text with no newline, so the text is parsed with that newline.
* The XML grammar cannot save more than about 1 KB of open tag names (not guarded; spec section 11).
