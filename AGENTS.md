# Working in Sub0Canvas

Instructions for agents and people continuing this project. Start with [docs/RESUME.md](docs/RESUME.md) (where it stands), then [docs/BACKLOG.md](docs/BACKLOG.md) (what is next, in order); [docs/DECISIONS.md](docs/DECISIONS.md)
says why things are as they are. A task with its own brief is in [docs/sessions/](docs/sessions/README.md): start a session with "Read `docs/sessions/<file>.md` and do it."

## What this is

Sub0Canvas is a library and a viewer for **layered documents**: a codebase held as revisioned files (the canvas), seen through layers (issues,
review notes, prose, plans, history) that are bound to **stable block identities** rather than line numbers. It began inside Sub0Squad, a local-model
coding squad, which remains its first consumer. Its direction is to become the backbone where agents, people and sources (git, GitHub) meet, and to
hold up on codebases of billions of lines.

| read | for |
|---|---|
| [Agent summary](docs/Sub0Canvas-summary.md) | the compact API map for consumers and new sessions |
| [docs/FEATURES.md](docs/FEATURES.md) | the feature set, built and planned, with the problems it tackles |
| [docs/RESUME.md](docs/RESUME.md) | where the work stands |
| [docs/BACKLOG.md](docs/BACKLOG.md) | what is left, in one ordered list |
| [docs/DECISIONS.md](docs/DECISIONS.md) | each decision, its reason and the seam that keeps it revisable; what is still open |
| [docs/DIRECTION.md](docs/DIRECTION.md) | the owner's direction, verbatim, that BACKBONE answers |
| [docs/BACKBONE.md](docs/BACKBONE.md) | the design: items, anchors, events, subscriptions, claims, the store, sources, the revision-aware index, the format, the slices; section 14: later use cases, amendments, open decisions, policies as data |
| [docs/CANVAS.md](docs/CANVAS.md) | the revisioned document: transactions, folded views, reads |
| [docs/LAYERED_DOCUMENT.md](docs/LAYERED_DOCUMENT.md) | layers, the issues layer, `layered-doc-1`, prior art |
| [docs/clean/block-discovery/](docs/clean/block-discovery/README.md) | finding blocks in any language: what is promised, how to use and extend it, the identity setting |
| [docs/clean/block-identity/](docs/clean/block-identity/README.md) | how a block's id follows edits and moves, changed lines, bodies by content |
| [docs/clean/layer-item/](docs/clean/layer-item/README.md) | the layer item and its JSON forms |
| [docs/clean/provider-seam/](docs/clean/provider-seam/README.md) | connecting a source to the viewer: its functions, the page's checks, commands |
| [docs/clean/views-and-extensions/](docs/clean/views-and-extensions/README.md) | pages, panels and drawn views a consumer adds as data |
| [docs/FOLDING.md](docs/FOLDING.md) | folding as one model: targets, detail levels, policy, requests, budget, annotations, the elision syntax; the `regionView` review |
| [docs/QUERY.md](docs/QUERY.md) | the `query-1` protocol: operations, bounds, cursors, the policy as data |
| [docs/VIEWS.md](docs/VIEWS.md) | pinned and unpinned views, refresh forms, R-PIN-1..13 |
| [docs/VIEWER.md](docs/VIEWER.md) | the viewer shell as built: what it does for a host and from a provider |
| [docs/AUTHORING.md](docs/AUTHORING.md) | the viewer becoming an authoring tool: the server, comments, inboxes, scenarios, slices V0-V5 |
| [docs/AGENT_REVIEW.md](docs/AGENT_REVIEW.md) | the agent's `review-1` commands and the git-ref log |
| [docs/CLI.md](docs/CLI.md) | the `sub0canvas` command line: every subcommand, its flags and its output |
| [docs/HEADERS.md](docs/HEADERS.md) | every public header in `lib/include/sub0canvas/`, grouped by what it is for |
| [docs/GIT_SOURCE.md](docs/GIT_SOURCE.md) | the local git source: live outlines, views pinned at a commit, the Web and Qt viewers |
| [docs/NATIVE_PROTOCOL.md](docs/NATIVE_PROTOCOL.md) | the native block-table protocol, its Wasm proving ground and the C++26 verifier |
| [docs/CHANGE_VIEWS.md](docs/CHANGE_VIEWS.md) | pull requests, spikes and local branches as layers, slices P0-P5 |
| [docs/ADAPTERS.md](docs/ADAPTERS.md) | git, forge and tracker adapters out of the box, with no side pipeline |
| [docs/SCALE.md](docs/SCALE.md) | scale, its one home: target profiles, requirements, indexes, budgets, measurements |
| [docs/MIRROR.md](docs/MIRROR.md) | the synthetic mirror: a seeded invented project and its truth |
| [docs/MOCK_SQUAD.md](docs/MOCK_SQUAD.md) | the mock squad: the consumer contract over the public API |
| [docs/K0.md](docs/K0.md) | timing the viewer's interactions |
| [docs/REQUIREMENTS.md](docs/REQUIREMENTS.md) | what consumers rely on, each with the test that checks it |
| [docs/USE_CASES.md](docs/USE_CASES.md) | who it is for and what each use case demands |
| [docs/TESTING.md](docs/TESTING.md) | the proving ladder and the testing requirements |
| [docs/INTEGRATION.md](docs/INTEGRATION.md) | how a change reaches Sub0Squad: a tag here, a pull request there |
| [docs/MODULES.md](docs/MODULES.md) | the modules, the boundary rules the build enforces, and when one moves out of this repository |
| [README.md](README.md) | the viewer, the input format, building and consuming the library |

## Layout

* `lib/include/sub0canvas/*.hpp`, `lib/src/*.cpp`: the C++23 library, namespace `sub0canvas`. Pure: no I/O, no threads, no clock reads, no environment.
  `lib/src/*.hpp` are private, and `lib/internal/*.hpp` are shared with `app/` only. It is a set of modules, one target each ([docs/MODULES.md](docs/MODULES.md); the list is `cmake/modules.cmake`);
  `sub0canvas::sub0canvas`, what a consumer links, is all of them.
* `treesitter/`: pinned private C sources for the tree-sitter outliners in the blocks module (the grammars are the CPM pins in `treesitter/CMakeLists.txt`), with their MIT notices.
* `protocol/`: `sub0canvas_protocol`, the transport-independent record and frame codec ([docs/NATIVE_PROTOCOL.md](docs/NATIVE_PROTOCOL.md); its own MIT `LICENSE`).
* `lib/tests/`: C++ tests, one executable per area, those of `app/` included. Requirement tests go through `doc_driver.hpp` so they survive architectural change
  (TESTING.md). The helper is Sub0Platform's `sub0platform/testing/check.hpp`, fetched for the tests only.
* `app/`: the code that does the I/O, never under `src/` (the viewer's). The static library `sub0canvas_io`: `git_source` (the git `DocumentSource` and process
  Its `sub0canvas edit` and `claim` commands ([docs/CLI.md](docs/CLI.md)) are the one writer and claim store for a directory, git or not: claims are logged in
  `.sub0canvas-lock/`, which is never committed (a committed claim book is refused).
  runner, the optional libgit2 adapter), `file_log` (the file `Log`), `browse_session`. The executable `sub0canvas` (`snapshot`, `history`, `serve`, `coverage`, `declared`, `uses`, `fold`, `view`, `review`, `scope`; [docs/CLI.md](docs/CLI.md)). The optional Qt viewer `sub0canvas-desktop` (`SUB0CANVAS_BUILD_DESKTOP`).
* `index.html`, `src/`: **the** Web viewer, the Canvas shell (no build step, no dependencies). `index.html?repo=NAME` reads a local
  repository on demand through the server. Other pages are not products: `fold-lab.html` (the folding lab), `wasm/outline.html` (the opt-in Wasm experiment).
  `test/*.test.js`: the node tests of the viewer and the tools (ctest `test_viewer`).
* `tools/`: the viewer's tools (`gen-fixtures`, `serve` and its routes `rpc`, `fold-lab`, `saved-views`; `vscode-fold`, `screenshots`, `scale-check`); `git-fixture.mjs` (the invented 200-commit repository, captured in
  `fixtures/git`); `check_modules.cmake` and `area_gate.cmake` (module boundaries and area gates, [docs/TESTING.md](docs/TESTING.md)); `trace/` (needs against rules, code and tests, [its README](tools/trace/README.md)); `mirror/` ([docs/MIRROR.md](docs/MIRROR.md), `npm run mirror -- <mode>`); `k0/` ([docs/K0.md](docs/K0.md), label `timing`, budgets and baselines in
  `perf/k0/`); `gold/` (the local-only extraction, output under `out/gold/`); `format/` (the format's content ids); `check_*.cmake` (the quick-tier rule checks).
* `wasm/`: the opt-in Wasm reader experiment, built when `SUB0CANVAS_WASM_COMPILER` is set (NATIVE_PROTOCOL.md).
* `bench/`: the scale harness ([docs/SCALE.md](docs/SCALE.md) 6.0; [docs/TESTING.md](docs/TESTING.md), "Performance"): `corpus.*` (the seeded corpus and edit stream,
  tested by `test_corpus`), `rng.hpp` (the one deterministic generator), `bench_*.cpp` (the rows of `Sub0Canvas_Bench`, run through Sub0Perf). Option
  `SUB0CANVAS_BUILD_BENCHMARKS`.
* `perf/`: `metrics.json` (the deterministic metrics, judged in every tier by `Sub0Canvas_Bench_metrics` and `_smoke`); `baselines/<id>.json` and `k0/<id>.json`
  (timings of one platform, named by its specification, `tools/platform-id.mjs`; a public repository carries no machine names).
* `consumer/mock_squad/`: a separate CMake project that fetches this checkout through CPM as Sub0Squad does and links only the public target
  ([docs/MOCK_SQUAD.md](docs/MOCK_SQUAD.md)); run as `test_consumer_mock_squad` (label `full`).
* `fixtures/`: test data by kind, each with its origin, checking test and refresh command in [fixtures/README.md](fixtures/README.md).
* `cmake/`: the CPM bootstrap, `sub0_deps.cmake` (the family's refs) and toolchain adapters. `CMakePresets.json`: presets and the quick, full and timing tiers.
* `.githooks/pre-push` (the gate), `.github/workflows/` (`ci.yml` smoke, `ci-full.yml` full), `.ci/local.json` (the local CI levels).
* `antigravity/`: the Antigravity plugin and its MCP server (`bin/sub0canvas_mcp.py`, `plugin.json`, `skills/`).
* `vscode-extension/`: the VS Code extension alpha (`package.json`, `extension.js`; publishing parked, [BACKLOG.md](docs/BACKLOG.md) item 27).
* `docs/`: the documents above; `docs/clean/`: the clean-room blocks; `docs/sessions/`: briefs for follow-up sessions; `docs/reviews/`: dated review records; `docs/screenshots/`: the README/GIT_SOURCE images; `docs/branding/`: canonical brand images (`banner.webp`, `icon.png`, `logo.png` — `vscode-extension/images/` keeps byte-identical copies enforced by `vscode-extension/test_manifest.py` and `tools/check_tracked_files.cmake`).

## Build and test

Every test and the pre-push gate run with no inherited git repository (`GIT_DIR` and friends unset): tests make throwaway repositories, and a hook's `GIT_DIR`
once sent their writes into this one. Keep that true for any new script that runs git in a temporary directory (`check_git_env_isolated` guards ctest).

```bash
cmake --preset default -G Ninja -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++   # CPM_SOURCE_CACHE: the global cache, below; gcc 14 is the floor
cmake --build --preset default
ctest --preset quick      # what the pre-push gate and CI smoke run (the benchmark metrics included); ctest --preset full for everything but timing
ctest --preset timing     # the local timing run (mains power, quiet machine); never in CI
cmake -P tools/area_gate.cmake   # the area gate for what changed since origin/main (docs/TESTING.md, "Area gates")
npm test                  # the viewer alone
```

On Windows the toolchain is MSYS2 UCRT64 GCC (`C:/msys64/ucrt64/bin`) with Ninja. Put that directory first on PATH: the compiler's back end loads its DLLs from it, and without it the build stops at `sub0canvas_toolchain_check` (cmake/toolchain_gate.cmake), which names the directory. libgit2 is an option of this build (`-DSUB0CANVAS_USE_LIBGIT2=ON`), not a separate tree; the `libgit2` preset is for the benchmark's second backend only.

The GCC line above is one choice, not the only one. Clang also builds, configured the same way with `-DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++`, but only paired with libstdc++ 14 or newer headers — `<print>` comes from those headers, so the Clang version alone does not settle it (clang 19 with libstdc++ in Linux CI, clang 22 on Windows; no declared Clang floor yet). MSVC builds locally with no stated minimum and no hosted leg; MinGW gcc 16 is the owner's Windows compiler; no leg uses libc++; macOS/AppleClang does not build yet. Ninja is likewise the commands' choice, not a requirement: the presets pin no generator. And the toolchain gate enforces none of this: it is a build-time runnability probe for GNU/Clang/AppleClang (MSVC exempt) that catches the MSYS2 PATH failure above, and the only version check is GCC's floor of 14 (cmake/toolchain_floor.cmake, at configure time): any other below-floor compiler fails at compile time on a missing header. The full account is [docs/TESTING.md](docs/TESTING.md#the-toolchain-floor).

Dependencies come through CPM into one global cache outside every
repository (`CPM_SOURCE_CACHE=%USERPROFILE%\.cache\cpm`, a user-level variable; never a cache under `out/`, which a clean build or a new worktree
loses), and consumers on this machine build against the local checkout: `CPM_Sub0Canvas_SOURCE` and the other `CPM_<Name>_SOURCE` overrides are
user-level variables, so local sources are the default unless the fetched ref is wanted on purpose. Activate the pre-push gate once per clone: `git config core.hooksPath .githooks`,
and prove it with `python ../CraigHutchinson.github/tools/ci/hook_check.py --repo .`.

If `test_file_log`, `test_git_source` and `test_viewer` fail to write temporary files on Windows, check the checkout's integrity label (`icacls <checkout>`): a
`Low Mandatory Level` label is inherited by built programs. Building outside the checkout avoids it; changing the label is a security setting, so ask the owner.

## Dependencies

Every dependency ref is explicit and lives in one place. Third-party dependencies use a readable tag (`simdjson` `v5.1.1`). Fetch Tree-sitter and its grammars through the CPM pins in `treesitter/CMakeLists.txt`. The family's (Sub0Platform,
Sub0Perf, Sub0Fabric, and Sub0Canvas for the consumer rung) are in `cmake/sub0_deps.cmake`. **During development** (owner, 2026-12-02): a tag where the
dependency has a release to use, `main` where it has none, never a commit SHA (`check_deps_policy`, quick tier), so a fresh build checks the latest; a production
release pins tags. A `main` dependency is added with `NO_CACHE`, because the shared source cache would keep its first download for good. **On the owner's machine
`CPM_<Name>_SOURCE` is set** (a user-level variable), so the local checkouts are what is built; it beats the ref. To set one elsewhere (a CMake `-D` or an environment variable):

```bash
export CPM_Sub0Platform_SOURCE=/d/Craig/GitHub/Sub0Platform CPM_Sub0Perf_SOURCE=/d/Craig/GitHub/Sub0Perf CPM_Sub0Canvas_SOURCE=/d/Craig/GitHub/Sub0Canvas
```
```powershell
$env:CPM_Sub0Platform_SOURCE='D:\Craig\GitHub\Sub0Platform'; $env:CPM_Sub0Perf_SOURCE='D:\Craig\GitHub\Sub0Perf'; $env:CPM_Sub0Canvas_SOURCE='D:\Craig\GitHub\Sub0Canvas'
```

After pushing a consumer, read its CI run: a local pass uses the local checkouts and does not show what CI fetches. Push the library before the change that needs it.
Reconfigure after setting them. `CPM_Sub0Platform_SOURCE` names the Sub0Platform repository root. `test_consumer_mock_squad` always passes `CPM_Sub0Canvas_SOURCE` (this checkout) and the Sub0Platform source the build resolved. Change a ref in that file only.
The same table and rule are to be shared through the Sub0Perf / Sub0Platform tooling for Sub0Fabric and Sub0Squad (not done).

## Code style

* C++23, `-Wall -Wextra -Werror` with GCC and Clang, `/W3 /WX` with MSVC. The hosted Windows leg uses MinGW; MSVC is checked locally.
* camelCase for functions and variables, PascalCase for types, `kName` for constants; `#pragma once`; Doxygen `///` on every public declaration,
  saying what it is for and its contract, not restating the name.
* **Deterministic output** (docs/MOCK_SQUAD.md section 8): no `<random>` (engines, distributions, `std::shuffle`) outside `app/` and no `std::hash` in output paths: use `bench/rng.hpp` and a fixed hash; one generator
  draw per statement, never two in an argument list or operator chain. `tools/check_cxx_rules.cmake` (the quick-tier test `check_cxx_rules`) enforces this.
* **One current account.** One `layered-doc-1` shape in every writer, fixture and reader, with no compatibility readers or options; one copy of each helper; no
  dead code, stubs or unused options. A removed public symbol is listed under the "Unreleased / since v0.5.0" section in [INTEGRATION.md](docs/INTEGRATION.md), or its linked milestone entry, and added to
  `tools/check_one_account.cmake` (the quick-tier test `check_one_account`), as is a new shared helper's home.
* `[[nodiscard]]` on functions whose result matters; `std::format` and `std::print`; `std::expected` for fallible operations in new code.
* Line length about 160; comments explain why, and cite the doc section a rule comes from.
* JavaScript: no dependencies, Node 20+, `node:test`. The extension names the module kind: `.mjs` is an ES module (`tools/**/*.mjs` entry points;
  the folding lab's `src/*.mjs`, which need the server); `.js` is CommonJS, and `src/*.js` are classic scripts that also export CommonJS (the page runs from `file://` and
  tests `require` them). Change a file's kind only with its extension.

## Rules (the owner's standing rules)

This list is complete. Everything an agent or a person needs to work here is in this repository; nothing depends on notes kept outside it (an
assistant's local memory, a chat, a session card). When the owner gives a new standing instruction, add it here in the same change.

* **Git is the record of work done** (owner, 2026-12-02). Status pages, the backlog and briefs hold what is current and open: when work lands, remove its entry and add no log of what was built.
* **Keep a clean ship** (owner, 2026-12-02: "we are forward looking and shall keep a clean ship so we shall be willing to cleanup and remove tech debt as we come to
  improved architecture with a coherant [sic] backbone approach"). A slice that brings a better mechanism removes what it replaces, here and in the consumer, or names the
  slice that will; no compatibility path is kept just in case. A single file and many files are viewed through very similar views.
* **Move toward the final state** (owner, 2026-12-07: "we always move towards the final forward-looking state and minimise legacy upkeep where a logical
  consolidation and improvement work takes precedence"). When a fix or feature could patch a mechanism that is already slated for replacement, do the
  replacement work instead, or the part of it that removes the need, and carry the case as a conformance test for the new mechanism. A stopgap on a legacy path
  is only for a defect that blocks the owner and cannot wait for the replacement; say so, and name the slice that removes it.
* **Solve the hard problem and build the final shape** (owner, 2026-12-07: "We prefer solving the hard problem, aim for the final design increment, get things to
  the final shape over minor intermediate rewrites. We don't need features to stay fully functional while we iterate, we can break things as long as we put
  things back in the way we want them in the end and it all works. Make this the best effort and highest quality and ensure foundations are super solid as we
  go"). Fix a weak foundation before building on it. A feature may be broken between the slices of one change on its branch; what merges passes the gates and
  is whole.
* **Canvas stands alone; golden fixtures are generated here** (owner, 2026-12-07: "for a future golden fixture it should be codified into a generator and
  Sub0Canvas harness in the project - Sub0Squad is a consumer and not a dependency of the Canvas. Canvas uses and provides requirements but Canvas should be
  standalone and useable by other projects"). A golden or reference fixture is produced by a deterministic generator and harness in this repository, regenerable with
  one command and checked byte-identical, never captured from a consumer's run. No test, tool or document here treats a Sub0Squad (or any other consumer) run,
  build or checkout as a source of truth or a dependency; a consumer states its requirements and proves its own use against the public API.
* **Leave it better than you found it** (owner, 2026-12-03: "cleanup any incorrect state, remove old and obsolete when you find it. boy scout rules shall
  always apply"). A stale statement, a wrong status or an obsolete file, branch or path met in passing is fixed or removed in the same session. Ask the owner a
  direct question with options only when the right resolution is not clear.
  When you spot a concrete opportunity to unify implementations, reuse shared code, clarify module boundaries, deprecate obsolete APIs or remove
  technical debt, fix it within the active scope or record the owning backlog item or brief for follow-up.
* **Delegate design and testing** (owner, 2026-12-11): use a Sol agent for everyday design work and an Astra agent for complex work; use the smallest available model
  for MCP model testing. A new decision, requirement or aspect outside the plan is planned or reviewed at the appropriate level before it is treated as settled.
* **The one gate that may be skipped, for now:** the timing gate, deferred as [TESTING.md](docs/TESTING.md#performance) says; never the others.
* **The backbone is C++** (owner, 2026-12-03). Sub0Canvas and Sub0Squad are built as a C++ backbone: outlining, folding, edits and claims have one
  implementation, in C++. The Python viewer is wanted and stays, as a client of the C++ browse API; it implements none of the backbone.
* **The terminal text is the product** (owner, 2026-12-09: "Remember that the fundamental usecase is for an agentic user seeing the output of a view fold on a
  terminal like text console. The js viewer is only a presentation aid, ensure that moving forward we ensure to keep a clear division of responsibility and fix
  tech debt where the division was not clear."). A view is designed as the text an agent reads: whatever it can show or be asked, `sub0canvas` can print and
  take. The viewer names settings, calls the same operation and draws the answer; it does not list a repository, choose what to read, apply a limit or decide
  what a view holds. A feature the viewer needs is built in the library or the tool first. See [DECISIONS.md](docs/DECISIONS.md#14-the-terminal-is-the-product).
* **Folding tests read the sandbox, not our own sources** (owner, 2026-12-10), which change between runs. [fixtures/sandbox](fixtures/README.md) is a frozen
  project; `tools/sandbox.mjs` builds it with fixed commits and working changes, and `test/sandbox.test.js` compares the command's and the server's text.
* **A gap found on a production file goes into the sandbox** (owner, 2026-12-10: "when a gap is found on production files they are added to the fixed
  sandbox"). A file that folds, outlines or prints wrongly in real use is reproduced in `fixtures/sandbox/tree/edge/` in the change that finds it: the
  smallest file with the same shape, written here and never copied (this repository is public). Run `npm run fixtures:sandbox` and review the answers; one
  that is still wrong is also listed in [BACKLOG.md](docs/BACKLOG.md#folding-test-sandbox), so the fix shows as a change to its expected text.
* **Keep terminal and agent actions direct** (owner, 2026-12-04). A local operation that takes ordinary arguments should be usable as a short command with readable text output.
  JSON is an interchange form for Web and programmatic clients. All forms map to the same typed operation in the backbone. See [DECISIONS.md](docs/DECISIONS.md#13-terminal-commands-and-interchange).
* **Ask before downloads, installs or credentials.** **Tree-sitter grammar downloads are approved** (owner, 2026-12-03: "All listed grammars", then of
  HTML, JSON, YAML, XML and CSS: "Add them and extend the list as we should fully utilise what tree-splitter [sic: tree-sitter] can provide our project (licenses permitting if
  the grammers [sic] may have independnet [sic] licenses)"): fetch through CMake CPM, pin to a release and build. **Each grammar has its own licence:** check it before
  use and ship its notice; ask the owner when it is not permissive, is unclear, or the grammar needs more than C or C++ sources to build.
* **Do not stop at an open question** (2026-11-30): take the best-judgment choice, record it as provisional in [DECISIONS.md](docs/DECISIONS.md) section 9 with each
  arm's pros and cons and the real data or use case that would settle it, and reassess it when that exists; where one must be settled to go on, measure the arms
  (an A/B). What these rules reserve for the owner (pushing, publishing, downloads, installs, credentials) still waits.
* **Commit as you go** to `main` (fetch, rebase, build, test); **pushing and merging done work is permitted** (owner, 2026-12-01: "Remember standing rule that
  pushing and merging done work is permitted for all Sub0 projects"): once work is done and its checks pass, push and merge it without asking, then say what
  went where; never force-push or skip hooks. **Version tags have standing permission** (2026-11-30): create and push them as needed, once the release checks in
  [INTEGRATION.md](docs/INTEGRATION.md) pass; this does not cover moving a pushed tag. Work in your own full clone, never a linked worktree or a checkout
  another session holds (never stash, reset or switch branches in one); commit only your own files. Commit as the owner's GitHub identity already set in the
  clone, with a `Co-Authored-By` trailer for the agent.
* **Clean up as you go** (standing permission): once work is merged, superseded or obsolete, delete its branches (local and remote), worktrees and
  stale folders (old run data under `out/`) without asking, after checking that it really is merged or superseded. "Never throw work away" protects unique,
  unmerged work only.
* **A mistake gets a guard** (owner, 2026-12-08: "if a mistake is made consider workflow to avoid if viable for future"): after fixing one, add the check, ignore
  rule or hook step that would have stopped it, or say why none is viable. Stage files by path, and run profilers from a scratch directory;
  `check_tracked_files` (quick tier) refuses a tracked binary or large file.
* **This is a public repository: never name or link a private repository** (the pre-push gate checks, `private_names.py`). **Closed-source
  codebases used as references are described by their shape and numbers only**: never their name, owner, internal tools, tracker keys, paths,
  titles or links, in files, commit messages or anything posted. Their code, and anything derived from it that is not anonymised, is never uploaded.
  Private proving grounds publish anonymised numbers only (R-CHG-9). The owner's
  clone carries a local-only guard for this (under `.git/`, never tracked); if a commit or edit is refused by it, rephrase, never bypass it.
* **The family's conventions apply** (2026-11-30): [CI strategy](https://github.com/CraigHutchinson/.github/blob/main/docs/ci-strategy.md) (local first; smoke and full tiers through
  the shared workflows, pinned by commit; `.ci/local.json`; the self-tested pre-push hook; timing local only; the `ci:*` labels), the
  [decision records](https://github.com/CraigHutchinson/.github/blob/main/docs/decisions/README.md) (Sub0Perf for performance, one machine lease for timed work) and the
  [forge rule](https://github.com/CraigHutchinson/.github/blob/main/docs/forge.md). Test labels are one tier plus `area:<name>`. Follow them; a departure is recorded with its reason, and a
  change to a convention is made there first.
* **The shared contracts are Sub0Fabric's** (2026-11-30, [its CONTRACTS.md](https://github.com/CraigHutchinson/Sub0Fabric/blob/main/docs/CONTRACTS.md)): record bytes, the log, both cursors, stream names, the git ref
  store and the request envelope. Do not define a second one here; change the contract and its vectors there first ([docs/DECISIONS.md](docs/DECISIONS.md) section 11).
* **The modules are part of the design** (2026-11-30, [docs/MODULES.md](docs/MODULES.md)): every library file, test and benchmark row belongs to one module
  of `cmake/modules.cmake`; a new file is listed in the change that adds it. A new dependency between modules is a design change: say why in the commit, and
  never add one only to make a build pass. Before a push, run the area gate for what changed, tests and, for a change to a timed module, its benchmark rows
  (`-DBENCH=ON`; [docs/TESTING.md](docs/TESTING.md), "Area gates"); a skipped or deferred timing run is said so.
* **Judge every design on three axes together** (2026-11-23): **data-driven** (behaviour in policies and formats a client may supply, not
  hard-coded), **extensible** (a seam with more than one implementation proved, even if the extra ones are proofs of concept run only as
  build or release gates) and **performance at the core** (scale is a design input; the budgets in SCALE.md and the review's section 5 apply to
  every new module).
* **Report faithfully**: regressions named, skipped steps said, numbers with their noise. Never throw work away.
* **Be critical of the design as you employ it**: note the defects, smells, seams that resist extension, and determinism or performance risks you meet, with the work
  done, the issues faced and the related areas that could improve, in a per-session `<task>-notes.md` in [docs/sessions/](docs/sessions/README.md), committed with
  the work. Fix in the same change what belongs to the current work; the rest become briefs pointed at from the backlog. At close, move what survives into RESUME,
  BACKLOG and the design doc, and delete the notes with the brief in the same change.
* **CI**: smoke on every push and pull request; the full tier on `v*` tags, `ci:full`, dispatch and a change-gated weekly run. **Never dispatch the
  full tier after a routine push**: verify locally (`ctest --preset quick`, or `full`) and check only the smoke run after pushing. Full runs are for
  releases and version bumps; the one exception is a change that only another platform can prove (a Windows runner's behaviour): batch such
  changes and dispatch once. **Timing is measured locally only; deterministic metrics gate in every tier; the improve loop is Sub0Perf docs/PERF_LOOP.md** (one verdict
  line per step; the family's performance tooling, fetched for its tooling only).
* **Pull requests may auto-merge** (owner, 2026-12-07): a ruleset on `main` requires the `merge-gate` check, which passes when smoke passed on the head commit; admins
  bypass it, so direct pushes still work. A departure from the family standard, which requires `ci/policy`: that waits for the full tier or a local attestation, and
  this repository verifies the full tier locally.
* **Follow-up work** that belongs in its own session is a brief in [docs/sessions/](docs/sessions/README.md) (its workflow is there), listed there and pointed at from
  the backlog; never left in a chat or a session card, which other devices cannot open.
* **The name**: the project is **Sub0Canvas** in prose, docs, commit messages and URLs (`https://github.com/CraigHutchinson/Sub0Canvas.git`). Code and
  build identifiers stay lower-case: namespace `sub0canvas`, target `sub0canvas::sub0canvas`, headers `sub0canvas/*.hpp`, the CMake project name
  `sub0canvas`, `SUB0CANVAS_*` options, the npm package name. Do not rename those without the owner.
* **Changes the squad consumes** go here first, then reach Sub0Squad: it follows `main` during development and a production release pins a tag ([docs/INTEGRATION.md](docs/INTEGRATION.md)).
* **Sub0Squad is adopting Sub0Canvas** (owner, 2026-12-22; its `docs/sessions/canvas-view-adoption.md`). Sub0Squad builds from `main`, so list every
  breaking public change in INTEGRATION.md as it lands, and raise its `cmake/dependency_minimums.txt` when it starts to need one.
* **A change updates its block.** Code or a contract owned by a captured block ([docs/clean/](docs/clean/README.md)) changes with that block's spec and known
  issues ([workflow](docs/clean/WORKFLOW.md) section 7).
* **Docs**: each fact has one home, and a brief links to it rather than copying it. Status lives only in RESUME and BACKLOG, never in a brief or in the
  document table above. Retire a document once its content is integrated; git keeps it.
