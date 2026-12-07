# Follow-up session: validate the clean-room blocks on a machine with a C++23 toolchain

Part of the clean-room documentation ([docs/clean/](../clean/README.md); how a block is captured is its [WORKFLOW.md](../clean/WORKFLOW.md)). Backlog: none yet; add an item when this is picked up.

## Goal

Two clean-room blocks, **[layer item](../clean/layer-item/README.md)** (B2) and **[views and extensions](../clean/views-and-extensions/README.md)** (B18), were written in a container whose compiler could not build the C++ tests: GCC 13.3 has no C++23 `<print>`
(`lib/tests/test_support.hpp:11` includes it; GCC 14 or later, or Clang with a standard library that has `<print>`, is needed). Every rule that C++ enforces is therefore marked **read, not run**.
Run the C++ build and tests on a machine that has the toolchain, turn each read-not-run mark into a run result or a recorded failure, and settle the findings that only a run can settle. Do **not** change a rule to make a test pass: if the code and the spec disagree, record it and, where the code is wrong, fix it test-first.

## Left

| # | work | how |
|---|---|---|
| 1 | Build and run the C++ suite | `cmake --preset default && cmake --build --preset default && ctest --preset default`. Record the compiler and version, the pass and fail counts, and every failing test by name. Compare the failures with `main` before touching anything |
| 2 | Turn the layer-item C++ marks into run marks | the rules citing C++ tests are L1, L3, L4, L6, L7, L9, L11, L13: `test_store.cpp` lines 147, 202, 222, 316, 317, 397, 649 and `test_query.cpp` lines 400, 495, 497. Run them (`ctest -R "store|query" --output-on-failure`), then in `docs/clean/layer-item/spec.md` change each `[built (C++): ...]` to `[built: <test>]` and update the legend; if a cited line no longer checks what the rule says, fix the citation |
| 3 | Settle conflict **C4**: does `test_query.cpp:495` still pass | it asserts a link projects as `[{"kind":"discusses","key":"decision"}]`, but `snapshot.cpp` (`writeStoredLayerItemMembers`) now writes `health` and, when a receipt exists, `seen`. If the test passes, find why (a layer or path that skips health) and correct the spec's L9 wording; if it fails, it is failing on `main`: report it, and fix the test or the writer as the owner decides (plan P8) |
| 4 | Add the C++ tests for rules marked *built, no test* (layer item plan P4) | each seen failing first with its code removed: L2 (`rejected` for an empty key or a non-object `data`), L8 (states, and *orphaned* never stored), L10 (hidden-tag and visibility-authority link omission), L12 and L12a (column, range and document-anchor members and validity), L14 (layer meta), L15 (a store layer owning its name) |
| 5 | Run the whole JavaScript suite with the native build present | `npm test` with `build/default` present: 55 tests skip here because `sub0canvas` is not built. Record which of them now run and pass |
| 6 | Explain the one test that fails on this host | `test/history.test.js`, "the captured plumbing output is what the generator makes (byte-identical)": `log-path-docs.z differs`. It fails on a clean checkout of `main` in the container. Run it on your machine; if it passes there, the cause is the host's git or zlib: compare decompressed content instead of the compressed bytes (a change of its own, test-first) |
| 7 | Time nothing, and baseline nothing | the owner's rule: the performance gate may be skipped for a push whose only failure is timing, saying so ([RESUME.md](../RESUME.md), "Performance gate, for now"). This task changes no hot path |
| 8 | Update the clean-room docs from the results | `docs/clean/layer-item/spec.md` marks, `plan.md` (remove P3, P4 and P8 when done), `README.md` status line (drop the "could not be run" sentence), `provenance.md` conflicts (C4 settled), and the state in `docs/clean/BLOCK_MAP.md` (B2 "captured" without the parenthesis) |

## Done means

* A recorded C++23 build and `ctest` result with the compiler version, in the PR body.
* No `built (C++)` or `read, not run` wording remains in `docs/clean/layer-item/`; each such rule is `built: <test>` with the test seen passing, or `built, no test` with a new test seen failing first and then passing, or a recorded disagreement.
* C4 is settled and its outcome is in `provenance.md`.
* Any code or test fix is its own commit with the test seen failing first; the docs commit follows.
* The brief is deleted in the same change that closes it, after what survives has moved to the docs above ([README.md](README.md), step 3).

## Environment and constraints

* Toolchain: GCC 14 or later, or Clang 18 or later with a libstdc++/libc++ that provides `<print>`. The repository sets `CMAKE_CXX_STANDARD 23`; `cmake/print_link.cmake` handles linking `std::println`. The first configure fetches dependencies through CPM (simdjson, Sub0Platform, Sub0Perf, Sub0Fabric, Tree-sitter grammars), so the machine needs network access to GitHub.
* The owner's standing rules apply ([AGENTS.md](../../AGENTS.md)): ask before downloads, installs or credentials. Installing a compiler is an install.
* Work on a branch from current `main`; merge `main` into it rather than discarding local work; squash-merge the pull request.
* What this branch is: PR #24, a **draft**. It carries the block map, the workflow, both blocks and the `src/model.js` fix. Read [docs/clean/BLOCK_MAP.md](../clean/BLOCK_MAP.md) sections 5 and 6 (naming and duplication) for the registers that follow-up reviews can pick from; they are not part of this task.
