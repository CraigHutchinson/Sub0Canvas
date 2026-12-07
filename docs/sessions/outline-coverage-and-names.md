# Follow-up session: outline coverage flags, the C and C++ extension table, well-formed qualified names

Backlog: [Robust outlining](../BACKLOG.md#robust-outlining-one-outliner). Design: [BLOCK_DISCOVERY.md](../BLOCK_DISCOVERY.md) 4.5, [DECISIONS.md](../DECISIONS.md)
sections 9 and 12, [FOLDING.md](../FOLDING.md) 14.4 (the address grammar), [treesitter-language-rollout.md](treesitter-language-rollout.md).

## Goal

Four owner decisions (2026-12-07), designed by a read-only review and ready to build. Four independent development tasks follow; no two touch the same file.

1. **`.h` and `.hpp` are C++ headers.** The C and C++ extension table is complete and decided, not provisional.
2. **Tree-sitter first; every other file is flagged.** A file whose language has no tree-sitter provider says so, so the gaps are visible instead of silently read
   by `braces@5` or by nothing.
3. **Qualified names are well formed everywhere** (`__init__`, `~X`, `operator()`, nested scopes), proved by one table-driven conformance suite.
4. **The heap-per-block row is re-targeted** (the owner accepted the longer qualified names), and the consumer rung's Sub0Platform source is fixed.

## 1. The C and C++ extension table

Rewrite `kBuiltinExtensions` and its comment in `lib/src/blocks.cpp` (about line 515).

* C grammar: `.c` only.
* C++ grammar (`cpp`): sources `.cc .cpp .cxx .c++ .cp .C`; headers `.h .hh .hpp .hxx .h++ .H`; inline and template files `.inl .ipp .tpp .tcc .txx`;
  modules `.ixx .cppm .ccm .cxxm .c++m .mpp`; Arduino `.ino`. Matching stays case-sensitive, so `.C` and `.H` are listed.
* Why C++ for headers: C++ headers do not parse as C, and the C++ grammar reads C declarations. On the private sample 1,263 identities were unplaced with `.h`
  read as C against 414 as C++.
* `.cu` and `.cuh` get the language `cuda`, served by `treesitter-cpp@1` (a line in `builtinProvider`). A kernel launch is damage inside a body, which the
  provider already treats as non-structural; a CUDA grammar replaces the mapping if one arrives.
* `.m` and `.mm` stay `objective-c` on `braces@5`, flagged legacy (section 2). `.inc` is not mapped (PHP, Pascal and assembler use it too): it appears in the gap report.
* A `.h` that is really Objective-C is data: `Languages::disambiguates(extension, language, lineStarts, window)`. Built in: `.h` becomes `objective-c` when a line in the
  first 4 KiB starts with `@interface`, `@protocol` or `@implementation`. `Languages::detect` takes a `head` parameter in place of `firstLine`; `outline()` passes
  `text.substr(0, 4096)`.
* DECISIONS: delete the section 9 provisional row for `.h`; add a section 12 row. Update BLOCK_DISCOVERY 4.5 and the rollout brief step 2.

Tests (`test_blocks`, table-driven): every extension above maps to its language, `x.cu` gives `cuda` with provider `treesitter-cpp@1`, `a.h` with `@interface Foo` gives
`objective-c`, `a.h` without it gives `cpp`, `a.inc` gives no language.

## 2. Flagging languages with no tree-sitter provider

* `Outline` gains `OutlineSupport support` (`blocks.hpp`): `tree` (a tree-sitter provider), `legacy` (a hand-written provider due for removal), `none` (no provider;
  an empty `language` means it was not detected). It is separate from `partial` (recovery from damage) and from an empty `nodes` (supported, no blocks).
* `OutlineProvider` gains `virtual bool legacy() const { return false; }`; `BracesProvider` and `MarkdownProvider` return true. Rollout step 5 deletes it with them.
* **Remove the `braces@5` fallback for unknown extensions now.** Delete `setFallback` (`blocks.hpp` and `blocks.cpp`; `defaultLanguages` is its only caller). Unknown
  extensions get support `none` and no code blocks; marker regions and line folds still work. `braces@5` stays only for `.cs .java .js .mjs .ts .go .rs .m .mm .swift .kt`,
  flagged `legacy`. List `setFallback` in INTEGRATION "breaking" and in `tools/check_one_account.cmake`.
* Cost: one enum per outline and a map increment per reindexed file that already happens (`block_index.cpp`, the count near line 624). Nothing on the parse path changes.
* Data-driven: a client sets support by which provider it registers.

Wire format: every change is an additive member, written only when the value is not `tree`, so documents served entirely by tree-sitter stay byte-identical.

| surface | change |
|---|---|
| snapshot and history JSON | `index.coverage`: array of `{language, extension?, provider, support, files}`, sorted by those fields; `extension` only when `language` is empty. Files with no provider are counted too (the `if` near `block_index.cpp:624` skips them today). A file entry (`snapshot.cpp`) gains optional `support`. |
| query-1 | a `coverage` operation taking `path` (a folder), returning the same rows for files below it, bounded by `maxScan`; add to `kOps` (`query.cpp`) and QUERY.md section 2. `tree` file entries gain optional `support`. |
| CLI | `sub0canvas coverage [--rev R] [PATH...]`: counts every file (no `isSupportedPath` filter), reads paths from the source listing and the first line only for files without an extension. Text lines such as `legacy  java  braces@5  12 files -- migrate` and `none  .kts  3 files`; `--json` gives the same rows. |
| fold | `FoldStructure` gains `support` (`outline.hpp`, `outline.cpp`); `app/fold_tool.cpp` writes it; the text view prints one note line. |
| browse | `BrowseFile` gains `language`, `provider`, `support` from a new `BlockIndex::outlinerOf(path)` so a file is not outlined twice (`app/browse_session.cpp`). |
| viewers | Web: a badge "legacy outliner" or "no outliner" (`src/model.js`, `src/view.js`, `src/fold-lab.mjs`). Qt (`app/desktop_viewer.cpp`): a file-list badge. Python (`python/browse_module.cpp`): `support` in the file dict and a note in the viewer. |

None of Sub0Fabric's contracts change (record bytes, log, cursors, stream names, ref store, envelope; DECISIONS section 11); the native block table in `protocol/` is untouched.

Requirements to add to REQUIREMENTS.md:

* **R-BLK-15:** each outline reports `tree`, `legacy` or `none`, separately from `partial` and from an empty outline. Test (`test_blocks`): `x.java` is `legacy` with `braces@5`,
  `x.kts` is `none`, `x.py` is `tree`, an empty `x.cpp` is `tree` with no nodes, damaged C++ is `tree` with `partial`.
* **R-BLK-16:** a gap report gives deterministic file counts per language and support level for a scope. Tests: `test_query` (`coverage` on a fixture folder gives exact rows),
  `test_block_index` (`index.coverage` absent when everything is tree-sitter), a CLI text test, `test/*.test.js` for the badge.

## 3. Qualified names (R-BLK-17)

The grammar: `qualifiedName` is written the way the language writes it (`::` for C and C++, `.` for Python, no scopes for CMake); the address joins the segments with
`/` (FOLDING.md 14.4 #2); duplicates take `@nameLine` (14.4 #1); an unnamed block is addressed `first-last`.

Defects found by reading the code. Fix each, bump the provider version, and write the conformance rows first (they fail today):

| id | defect | fix |
|---|---|---|
| D1 | Python addresses do not split: `sourceAddress` (`outline.cpp` about 324) splits only on `::`, so `path#C/m` never resolves | the separator is language data (`::`, `.`, none); split on it |
| D2 | access sections write `/` into `qualifiedName` (`c_family_provider.cpp` about 319: `A/public`) | write `A::public`; the address is still `A/public` (fold targets only, no identity change) |
| D3 | operator names contain the separator (`operator/`, `operator/=`) | in an address an `operator` segment takes the rest of the string |
| D4 | operator spacing is not normalised (`leafText`: `operator ()` differs from `operator()`) | no whitespace inside the symbol; one space before a word |
| D5 | template specialisations are inconsistent (class `Box<int>` drops arguments, function `f<int>` keeps them) | drop arguments in both; primary and specialisation are told apart by `@line` |
| D6 | nested Python functions are flattened (`python_provider.cpp` about 293: `outer.inner.deep` becomes `outer.deep`) | keep a stack of enclosing names |
| D7 | every `TEST(Suite, Name)` block is named `TEST` | a definition with no return type whose parameters have no declarator is a macro invocation; name it by its call text without whitespace: `TEST(Suite,Name)` |
| D8 | every CMake command is named by the command | name target commands by their first argument (`add_library`, `add_executable`, `add_custom_target`, `add_test`; the `CPMAddPackage(x)` precedent at `cmake_provider.cpp:68`), from a data list |

Pinned as they are (not defects): anonymous namespaces are dropped; an inline friend is named where written (`A::swap`); `extern "C"` adds no scope; overloads are told
apart only by `@line`; Python `f = lambda` and class-level assignments are not blocks; `using X = int;` gives no fold target; a deduction guide is not a block (record any
fold-target entry it produces and judge it by these rules); CMake names keep the case written.

Conformance table (`lib/tests/test_treesitter.cpp`; source gives `qualifiedName (address)`):

* **Python:** `C.__init__`, `C.__call__`, `C.__eq__` (`C/__eq__`); async method `C.fetch`; staticmethod `C.s` with its span starting at the decorator; property getter and
  setter `C.x` twice (`C/x@3`, `C/x@5`); `Outer.Inner.m`; nested functions as fold targets `outer.inner` and `outer.inner.deep`; a class local to a function `f.L` and `f.L.m`.
* **C++:** `X::X`, `X::~X`, `X::operator()`, `X::operator<<`, `X::operator bool`, `X::operator const char*`, `operator new`, `operator new[]`; `A::operator/` (`A/operator/`);
  template class `Box::get` and the `Box<int>` specialisation also `Box::get` (told apart by `@line`); `template<> void f<int>()` gives `f`; in `ns`, `A::B::f` gives
  `ns::A::B::f` and `::g` gives `g`; `namespace { void h(){} }` gives `h`; `Outer::Inner::m`; overloads `f@L1`, `f@L2`; friend `A::swap`; `auto cb = []{}` in `ns` gives
  `ns::cb`, in `run` gives `run::cb`; `TEST(Suite,Name)`; fold targets `ns::Color` (enum), `U` (union), `A::public`; `extern "C" { void c(){} }` gives `c`.
  The owner's initialiser-list constructors (every layout, out-of-line `Request::Request`) are already covered; keep them in the table.
* **C:** `f`; `reg` (a function-pointer parameter); fold target `S` (struct).
* **CMake:** `my_func`, `My_Macro`, `add_library(core)`, `CPMAddPackage(fmt)`.

## 4. The heap row and the consumer rung's Sub0Platform source

**Heap row.** `perf/metrics.json` `index cold 1e5: live heap bytes per block` (about line 79): set `limit` to 332.6 (the existing ceiling on the row above, 1,596,464, divided by
4,800 blocks, so the two rows agree) and delete its `xfail`. Run `SUB0PERF_REASON="qualified names accepted by the owner: per-block ceiling 200 -> 332.6" cmake --build build/default --target Sub0Canvas_Bench_metrics_accept`
(it logs `{from:200, to:332.6, kind:"max"}` under `accepted`; delete `xfail` by hand if the target leaves it). Update TESTING.md (about lines 197 and 350) and SCALE.md (about lines 103 and 215).

**Sub0Platform source.** Fixable here; not special or legacy handling, so no issue is raised. CPM 0.43.2 applies `SOURCE_SUBDIR cpp` on top of `CPM_Sub0Platform_SOURCE` and calls
`add_subdirectory` only when `<source>/cpp/CMakeLists.txt` exists, silently doing nothing otherwise: the override must name the repository root. What misleads: Sub0Platform's
`project()` caches `Sub0Platform_SOURCE_DIR` as `.../cpp`, and copying that value gives `.../cpp/cpp` and no target. Fix:

* `CMakeLists.txt` (about lines 486-487): use `CPM_PACKAGE_Sub0Platform_SOURCE_DIR`, CPM's own cache entry, always the repository root.
* `consumer/mock_squad/CMakeLists.txt` (about line 23): after the `endif()`, fail loudly with `message(FATAL_ERROR ...)` when `Sub0Platform::sub0platform` is not a target.
* `AGENTS.md` (the dependencies paragraph): say "the Sub0Platform repository root". The pins live in `cmake/sub0_deps.cmake`.

## Tasks (no two touch the same file)

| task | files | merge | check |
|---|---|---|---|
| **T1 library core** | `blocks.hpp`, `blocks.cpp`, `block_index.hpp`, `block_index.cpp`, `outline.hpp`, `outline.cpp` (D1, D3, `structureOf`), `test_blocks.cpp`, `test_outline.cpp`, `test_block_index.cpp`; docs DECISIONS, REQUIREMENTS, INTEGRATION, BLOCK_DISCOVERY, rollout brief; `tools/check_one_account.cmake` | first | `ctest --preset quick`; read the reconciliation report for unknown-extension files losing blocks |
| **T3 providers** | `c_family_provider.cpp`, `python_provider.cpp`, `cmake_provider.cpp`, `test_treesitter.cpp` | after T1 | the conformance table green, provider versions bumped, the identity migration gate (R-BLK-10) read |
| **T2 surfaces** | `query.cpp`, `snapshot.cpp`, `app/fold_tool.cpp`, `app/browse_session.*`, `app/sub0canvas.cpp`, `app/desktop_viewer.cpp`, `python/`, `src/model.js`, `src/view.js`, `src/fold-lab.mjs`, their tests; QUERY.md, LAYERED_DOCUMENT.md | after T1, alongside T3 | quick tier and `npm test`; fixtures regenerated through their generators and byte-identical |
| **T4 build and perf** | `CMakeLists.txt`, `consumer/mock_squad/CMakeLists.txt`, `AGENTS.md`, `perf/metrics.json`, TESTING.md, SCALE.md | any time | `ctest --preset full -R test_consumer_mock_squad`, a hand configure with the `cpp` path fails loudly, `Sub0Canvas_Bench_metrics` passes |

Models (owner, 2026-12-07): Opus for design and review, Sonnet for development. Risks: removing the fallback retires blocks in unknown-extension files (R-BLK-10 reports
them, so it is not silent); D5 and D7 rename blocks, whose identities carry through the signature; T2's snapshot fixtures change only where a file is `legacy` or `none`;
exact-bytes metrics may need an accept with a reason.

## Done

All four decisions built, R-BLK-15 to 17 marked built, the section 9 `.h` row gone, and this brief deleted with its entry in [README.md](README.md) and the backlog.
