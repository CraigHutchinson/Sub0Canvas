# Testing: the proving ladder

Status: in force. L0, L1, L2 (the git fixture and the mirror), L3 at 10^5 lines, L4a and L4 run today; folding tests run over the sandbox ("The folding sandbox" below).

Every change climbs the ladder as far as its kind requires (the table at the end), **in this repository first**, before it is integrated into
Sub0Squad ([INTEGRATION.md](INTEGRATION.md)). A rung that is skipped is said so in the commit or pull request, never skipped silently.

| rung | what | where | runs | label |
|---|---|---|---|---|
| **L0 unit** | the library's rules, one behaviour per block of `CHECK`s, each naming its requirement (REQUIREMENTS.md): identity rules, transactions, folding, parsing, rendering; and properties against an independent model (`test_canvas_model`: 1,200 random transaction sequences) | `lib/tests/test_*.cpp` (C++), `test/*.test.js` (viewer, under ctest as `test_viewer`) | every change; CI smoke | `smoke` |
| **L1 golden** | goldens generated here: the mock squad's persisted attempts (three of them carrying recorded model replies), validated by the viewer (`test/mock.test.js`) and **replayed through the library** (`test_attempt_replay`: same blocks, identities one to one, same history, same issues); every recorded reply shape with its intended outcome (`test_replies`) | `fixtures/mock/`, `fixtures/replies/` | every change; CI smoke | `smoke` |
| **L2 use case** | a scenario a consumer depends on, with **hand-checked truth**: a git history's block identities, PR review comments landing on blocks, a recorded squad workflow replayed through the store, a scripted authoring session (actors, commands, expected views; AUTHORING.md section 6); a language's conformance corpus (block discovery plan, P1) | `fixtures/scenarios/<name>/` (inputs and `truth.json`), `fixtures/languages/<language>/`, a test per scenario | every change to what it covers; CI full when long | `smoke` or `full` |
| **L3 scale** | the budgets of SCALE.md section 6 on a synthetic corpus (10^5 to 10^9 lines) and, locally, on large public repositories | `bench/` (S0) | locally before a release, and for any change to index internals; **never in CI** (shared runners are too noisy) | `timing` (skips on battery) |
| **L4a mock consumer** | the library as a project the squad consumes: a separate CMake project (`consumer/mock_squad/`) that fetches it through CPM, a reference loop on the public API, a gate that reacts to the files, and hand-written scenarios (`fixtures/scenarios/squad`) with their persisted attempts (`fixtures/mock`); MOCK_SQUAD.md | `test_consumer_mock_squad` (`ctest --build-and-test`), `test_consumer_contract` | every change to what the squad calls or reads; before a Sub0Squad pull request exists | `full` |
| **L4 consumer** | the change inside Sub0Squad: its tests, and a tier 0 A/B when what a model sees changes | a pull request in Sub0Squad | each integration iteration | (Sub0Squad's own) |

## Requirements, not implementations

Tests state what consumers rely on, so that the architecture can move under them (owner, 2026-11-18). The catalogue is
[REQUIREMENTS.md](REQUIREMENTS.md); every test block names the ids it checks.

* **Assert what a consumer can observe**: an identity kept or lost, an anchor on the right function, a refusal that names the edit, a rendering a
  model reads. Do not assert how it is stored: no container sizes of internals, no event counts that are logging policy rather than behaviour, no
  spelling of an identity.
* **Go through the driver where the architecture is expected to move.** `lib/tests/doc_driver.hpp` is the one place that knows today's types. It
  finds blocks by name, compares identities without parsing them, reports history with the format's carry names, and builds items by field name (so a
  new field never breaks a test). When B1's store or S1's index arrives, the driver is rewritten and the requirement tests stay.
* **Compare against independent truth, never against the code's own output.** A model written from the requirement (`test_canvas_model`), the
  hand-written expectations of a scenario (`test_consumer_contract`), or hand-checked truth (L2). A generated golden is a regression check, not truth:
  `test_attempt_replay` holds the library to the attempts an earlier build wrote (identities mapped one to one, never by spelling), and every regeneration
  is reviewed by hand.
* **Pinned text is deliberate.** Renderings a model reads (R-REN) are pinned exactly, because their wording is the requirement and is measured in
  Sub0Squad. Everything else is checked by meaning.
* **A test that has never failed proves little.** When a check is new, break its input once and see it fail (the attempt replay was checked so:
  an anchor moved to another block in a copy of the fixtures fails it).
* **The library's contract is tested here.** A behaviour Sub0Squad relies on is checked in this repository, not only in Sub0Squad's tests
  (REQUIREMENTS.md, "Sub0Squad's use, mapped", lists what is still checked only there).

## Rules

1. **Truth is hand-checked, then frozen.** A scenario's `truth.json` is written by a person (or checked line by line by one), with a note of how. A
   test compares against it; regenerating truth from the code under test is never allowed.
2. **No network in a test.** GitHub and git data are captured to files once (`gh api ... > fixtures/scenarios/<name>/pulls.json`, `git log` output, a
   bundle of a small repository) and tests read the files. Capturing needs the owner's go-ahead for anything not already local; the GitHub adapter's
   live mode is exercised by hand, not by ctest.
3. **Deterministic.** Generators take a seed; outputs are byte-compared; no clock reads (time is passed in, BACKBONE.md section 4).
4. **Timing only locally; deterministic metrics everywhere.** Wall-clock numbers are measured locally on mains power and never in CI; a count or a size that does not
   depend on the machine is an ordinary test that gates in every tier ([Performance](#performance), below).
5. **Long suites are labelled `full`; wall-clock runs `timing`.** `ctest --preset quick` excludes `full` and `timing`, `ctest --preset full` runs everything but `timing`,
   `ctest --preset timing` runs only the timing run; the pre-push gate runs quick.
6. **Every claim in a design doc that a test can check is checked by one** (a budget, a recall, a byte-identical rendering).

## Running

```bash
cmake --preset default -G Ninja -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++   # CPM_SOURCE_CACHE set to share a cache
# Clang instead (needs libstdc++ 14 or newer headers; see "The toolchain floor" below):
# cmake --preset default -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build --preset default
ctest --preset quick          # L0 and L1 (what the pre-push gate and CI smoke run)
ctest --preset full           # everything except the timing run
ctest --preset timing         # the local timing run (Sub0Canvas_Bench_check); mains power, quiet machine
npm test                      # the viewer's tests alone
python ../CraigHutchinson.github/tools/ci/local_ci.py --level quick   # the declared local checks (.ci/local.json), all local compilers
```

Ninja in those commands is a choice, not a requirement: `CMakePresets.json` pins no generator (the `default` preset's description says it uses the platform default generator), so omitting `-G Ninja` configures with whatever generator CMake defaults to on the platform. Naming the compiler is likewise the command's job, not the preset's: a configure line with no `-DCMAKE_C_COMPILER`/`-DCMAKE_CXX_COMPILER` takes the platform default compiler, which may be below the floor below.

The test presets run git with [test/ctest.gitconfig](../test/ctest.gitconfig) as the global configuration, not your own: it carries Git for Windows' line-ending
default, so a test that expects a checkout to hold the bytes it committed fails on every platform. A test's own repository sets what it needs. This covers
runs through a test preset and the git command line only: not `npm test`, `ctest --test-dir`, or the libgit2 backend.

### Area gates

The library's modules ([MODULES.md](MODULES.md); the list is `cmake/modules.cmake`) are also the areas of the tests and of the timing gate.

**Always on, in the build and the quick tier** (so the pre-push gate and CI smoke hold them): the `sub0canvas_closure_<module>` programs (the build),
`check_modules` and `check_bench_areas`. Each library test links only its module (and its `TEST_DEPENDS`) and is labelled `area:<module>` beside its tier;
the tests of `app/` are `area:app`.

**For one change**, the area gate works out what it owes from the files changed since `origin/main` (committed, uncommitted and new):

```bash
cmake -P tools/area_gate.cmake                      # build, then the tests of the changed modules, of every module that uses them, and of app
cmake -DPLAN=ON -DBENCH=ON -P tools/area_gate.cmake # only say what would run
cmake -DBENCH=ON -P tools/area_gate.cmake           # also time the changed modules' own benchmark rows
cmake --build build/default --target gate_store     # one named module's tests; gate_store_bench times its rows
ctest --test-dir build/default -L area:store        # only that module's own tests
```

`-DSINCE=<ref>` takes another base, `-DAREAS="store;query"` names the modules, `-DDEPENDENTS=ON` also times the rows of every module that uses the changed
ones, and `-DTESTS=OFF` times only. A change to something every module shares (`cmake/`, `CMakeLists.txt`, `bench/`, `perf/metrics.json`) selects them all.

| | tests | timing |
|---|---|---|
| what is selected | the changed modules and **their users**, since an interface change breaks users | the changed modules' **own** rows: a user's code has not changed |
| how it is judged | ctest | Sub0Perf's `auto` per row filter: interleaved rounds against this platform's committed baseline, under the machine lease, deferred on battery |
| where it runs | anywhere | locally only, never in CI |

A row the platform's baseline does not hold is measured and cannot be judged, so the gate prints how many of the selected rows it judged: read that
line with the verdict.

A module with no benchmark rows of its own (`blocks`, `layers`) says so; a change to how it performs is timed with `-DDEPENDENTS=ON`. `identity`,
`replies`, `store`, `document`, `table_reader`, `history`, `query` and `review` have rows. The area timing gate is run by hand before a push; the
pre-push hook keeps Sub0Perf's own quick gate, which rotates through all rows within a time budget and cannot yet be told which areas changed
([DECISIONS.md](DECISIONS.md) section 9).

### Optional targets no default build covers

The presets leave these off, so a green tier says nothing about them. After a change to `app/`, `protocol/`, the block tables or the helpers they share, check
the ones it can reach, each in its own build directory.

| Target | Turn it on | What then checks it | Needs |
|---|---|---|---|
| [Qt desktop viewer](GIT_SOURCE.md#native-desktop-viewer) | `-DSUB0CANVAS_BUILD_DESKTOP=ON -DCMAKE_PREFIX_PATH=<Qt>`, Qt's `bin` on `PATH` | `test_desktop`, offscreen; `SUB0CANVAS_DESKTOP_TEST_SCREENSHOT=<file.png>` saves what it drew | Qt 6.4 or later, built by the same compiler (an `msvc2022_64` kit with the Visual Studio generator) |
| [libgit2 Git adapter](GIT_SOURCE.md#libgit2-split) | `-DSUB0CANVAS_USE_LIBGIT2=ON` | `test_git_source`, `test_viewer`, `test_desktop` | CPM downloads libgit2 the first time |

The desktop and Python tests are in no CI tier (they need Qt), and they assert block spans: **a change to what a span holds (block discovery S73) needs `QT_QPA_PLATFORM=offscreen ctest --test-dir build/desktop -R "test_python|test_desktop"` before it merges.** The doc-comment change of 2026-12-09 broke them unseen until a later run, and no check can stand in for them where Qt is not installed.
| [C++26 reflection verifier](NATIVE_PROTOCOL.md#c26-reflection-investigation) | `-DSUB0CANVAS_VERIFY_REFLECTION=ON` | compile-time assertions, `test_native_protocol_cxx26`, `test_native_protocol_parity` | a compiler with C++26 `<meta>` |
| [Wasm reader](NATIVE_PROTOCOL.md#webassembly-viewer-proving-ground) | `-DSUB0CANVAS_WASM_COMPILER=<em++>` | the parity case in `test/wasm.test.js`, skipped while `out/wasm` lacks the module; `wasm/browser.mjs` by hand | Emscripten; Firefox and geckodriver for the browser harness |

Every build with tests also compiles `wasm/reader.cpp` natively against its one module (`sub0canvas_wasm_reader_check`), which catches a broken include or
interface. Without Emscripten, it also compiles as a 32-bit native program with `build.sh`'s sources and include paths, and its C interface can be compared
with `native_block_reader` row for row. That checks the C++ at wasm32's pointer width, not the module, its loader or memory growth.

## The golden fixtures (L1)

Goldens are generated here, never captured from a consumer's run (AGENTS.md, "Canvas stands alone"). The attempts in `fixtures/mock/` are written by the
mock squad (`consumer/mock_squad`, `mock_squad <scenarios> <mock> --update`) from the scenarios in `fixtures/scenarios/squad`; three of them (`c1` to `c3`)
carry the replies of recorded model attempts on an invented calculator, and `g8` a compile message at three places with notes. Three tests read them:
`test_consumer_contract` (byte-identical to a fresh run, and the hand-written expectations), `test/mock.test.js` (the viewer loads and validates every
turn file; every anchor resolves to a live block) and `test_attempt_replay` (the library, fed each turn's texts and the verdict rebuilt from the recorded
items, gives the same blocks, identities one to one, the same history and the same issues, diagnostics at several places included, R-U1-4). A change that
moves them on purpose regenerates them and reviews the diff in the same commit.

## The git fixture (L2, G1)

`tools/git-fixture.mjs` builds an invented 200-commit repository from a plan (`fixtures/git/tinycalc`: the captured output of `git log`, `diff-tree`, `ls-tree`, `cat-file --batch`, a shallow clone's log; regenerated byte for
byte by `test/history.test.js`) and `fixtures/scenarios/g1-tinycalc/truth.json` holds the hand-checked identity history of five functions in seven scenarios. `test_revision_index` runs the library over the captured files
through a test `DocumentSource` whose pathspec emulation is itself compared with git's own path-limited logs, and over a `Canvas` as a second source; `test/history.test.js` runs live git (a repository it builds, a shallow and a
partial clone) against the same truth. A new adapter is checked the same way: captured data, hand-checked truth, a second implementation, a mutation.

## The synthetic mirror (L2)

`fixtures/mirror/seed-1/` and its generator ([MIRROR.md](MIRROR.md)): an invented project with a topic of changes and their exact truth,
including real-world edge cases the canvas does not handle yet. `test/mirror.test.js` keeps the fixture equal to its generator. Change views
(P0-P2) and the git adapter (G1) are checked against it.

## The folding sandbox

Folding tests run over the sandbox, never this repository's own sources (AGENTS.md, "Folding tests read the sandbox, not our own sources").
`fixtures/sandbox/` holds a frozen project (`tree/`, with the awkward shapes in `tree/edge/`) and the text `sub0canvas fold` answers for each case
over it (`expected/`). `tools/sandbox.mjs` builds it into a git repository with fixed commits and working changes, and `test/sandbox.test.js`
compares the command's and the server's text over it. A gap found on a production file is added to `tree/edge/` in the change that finds it
(AGENTS.md, "A gap found on a production file goes into the sandbox"); refresh with `npm run fixtures:sandbox` and review the diff. The full
directory table is in [fixtures/README.md](../fixtures/README.md).

## The mock squad (L4a)

`consumer/mock_squad/` ([MOCK_SQUAD.md](MOCK_SQUAD.md)) is a CMake project of its own: it fetches this checkout through CPM, as Sub0Squad's
`cmake/dependencies.cmake` does, links only `sub0canvas::sub0canvas` and compiles with its own `-Werror`, so it sees public headers and nothing else. The
top-level build runs it as `test_consumer_mock_squad` (`ctest --build-and-test`, label `full`: the first run builds the library a second time, about
30 s; later runs about 1 s). Its scripted model sends the replies of `fixtures/scenarios/squad/*.squad` through a reference loop and a gate that is a function
of the files; `test_consumer_contract` compares the outcome of each reply, the final files, the refusal texts and the identities with what the scenario
says, and the persisted attempt with `fixtures/mock/<name>/`. Those expectations are written by hand from the requirement and the T0 case each scenario
cites; a regenerated attempt proves only the writer's bytes. The proof that the scenarios are real is a mutation: break one library rule (make
`applyReply` non-atomic, accept a stale conflict, stop carrying identity through a rename) and a scenario goes red. Do it again when a scenario changes.

## The agent smoke

Can an agent that has only a short prompt and `sub0canvas review --help` finish a review round? `tools/agent-smoke/smoke.mjs setup` makes a scratch repository
with one source file and four comments by the owner, each calling for something different: fix a bug and commit it; answer a question and change nothing; leave
a decision to the owner (`held`); and refuse a report the code already handles (`dropped`). `check` judges the result from the log and from git, never from what the
worker says it did: one reply a comment, the expected states each with a reason, the bug fixed in a commit, no other code or file changed, no remote added and an
empty inbox after acknowledgement.

* **In ctest** (`test_agent_smoke`, no model): `selftest` shows that the checker fails a round nobody did and passes a scripted worker's.
* **With a model** (by hand): `setup --exe <sub0canvas> --dir <new directory outside this checkout>`, give the printed prompt to the agent and nothing else, then
  `check` with the same two arguments.
* **Results** (2026-12-01, Claude Haiku 5.5 at low effort, three fresh repositories): 3 of 3 passed, each in about 30 s with 5 to 8 tool calls. One of the three
  also tried an unrelated tool of its host, which was refused and touched nothing the check reads. The check does not judge calls outside the repository.
* **What this does not show:** one round of four short comments that say plainly what they want; no second round, no paged inbox, no refused request to recover
  from, no other model. Three runs do not give a failure rate.

## The synthetic corpus (L3, S0)

A generator (`bench/corpus.hpp`, built; its test is `test_corpus`) produces a project of any size on the fly from a seed: files in a directory tree, functions with realistic
token distributions, and a commit stream with edits, signature changes, renames, splits, merges, deletions, revivals and cross-file moves **at known places**, so the
generator is also the truth for identity at scale. Nothing at 10^9 lines is written to disk whole: a benchmark streams it.

`generateCorpus(CorpusSpec{seed, targetLines, KindMix})` returns the files, the block truth (one `Function` per block, with a generator `uid`) and statistics, and refuses more than 10^6 lines; beyond that `CorpusStream` and the pure `entry(spec, i)` sample a project
by index without holding it. `profileA()` is all code (seed 1, 10^5 lines: 262 files, 4,800 blocks, about 21 lines per block, 30% Python, 70% C++ with 30% of those headers); `profileB()` is the measured mix of SCALE.md (546 files in 365 entries: 181 sidecars, 92 images,
89 serialised, 34 text, 16 Markdown, 134 code files carrying 61% of the lines). `EditStream` returns commits with one truth per edit for nine edit kinds (edited, resigned, renamed, added, removed, revived, moved, split, merged) plus a new and a deleted file, one edit
per file per commit so every outcome is unambiguous; revival and moves use byte-identical function text, and a move follows the id only when the file losing the function is updated first. The generator is integer-only (SplitMix64, `bench/rng.hpp`, modulo picks): no `std::`
distribution, so the bytes do not depend on the standard library. Bodies are statement soup that compiles nowhere (they exist for token distributions and block structure); class bodies are not generated. `test_corpus` proves that `foldRegions` finds exactly the model's
functions in every file at 10^3, 10^4 and 10^5 lines and that an index fed 300 commits ends with one live block per live function; **not proved**: that the index assigns the truth's identity to each edit (step 2 of S0). **Left in the scale harness**: 10^7 and streamed 10^9 lines,
profile B in the benchmarks, change sets with known lineage (spike, carve-outs, supersession, stack, port) and wide branching, and the comparison of the index's identities with the truth.

## Performance

The `git ...` rows (`bench/bench_git.cpp`) time what the app asks git on each backend; the `libgit2` preset adds the second ([GIT_SOURCE.md](GIT_SOURCE.md#both-backends-stay-2026-12-08)).
The benchmarks are `bench/bench_canvas.cpp`, the executable `Sub0Canvas_Bench`, built with `SUB0CANVAS_BUILD_BENCHMARKS` (on at the top level) through the family's performance
tooling (sub0perf, in the Sub0Perf repository, fetched by CPM for its tooling only at a pinned commit, `CPM_Sub0Perf_SOURCE` on the dev machine). Library only,
on the seeded corpus; the numbers are in [SCALE.md](SCALE.md) section 6. Two hand-written scans of the corpus text (a brace scan and a `def` scan) are the environment controls of the tooling and the pair references for `foldRegions`. Two kinds of result, kept apart (the family rule):

| kind | what | where it runs |
|---|---|---|
| **deterministic metrics** | counts and sizes: blocks found against the generator's truth, events, bytes `layeredJson` writes (one turn, and eight turns with per-turn events and texts by id), live heap bytes and allocations (a counting `operator new` in the executable), regions found | every tier, as the ctest tests `Sub0Canvas_Bench_metrics` (judged against `perf/metrics.json`) and `Sub0Canvas_Bench_smoke` (every workload once), label `smoke`; about 11 s |
| **timing** | the benchmarks' wall-clock times, interleaved and calibrated, against `perf/baselines/<host>.json` | local only: the pre-push gate, the full level of `.ci/local.json` (a `perf` step marked `timing`, untimed on battery), and a developer's own runs |

The viewer's interactivity is timed separately by K0 (`node tools/k0/run.mjs`, test `Sub0Canvas_K0_timing`, label `timing`, local only, skipped on battery, a busy machine or
without a browser): [K0.md](K0.md), with the budgets of AUTHORING.md section 3.2 in `perf/k0/budgets.json` and a baseline per host in `perf/k0/<host>.json`. Its unit tests
(`test/k0.test.js`: the judge, the machine rules, the generated bundle, the DevTools client) need no browser and run in `npm test`.

Metric kinds in `perf/metrics.json`: `exact` for what must not move (counts, bytes written), `max` for a ceiling. Allocation counts differ between standard libraries (GCC's and
MSVC's differ by up to 2x here), so their ceilings are the larger of the two plus 25%, heap bytes plus 10%: they catch a blow-up, not a drift; the timing rows catch the drift.
The `max` metric `index cold 1e5: live heap bytes per block` is 332.6, the total-heap ceiling over the corpus's 4,800 blocks: above SCALE.md's first 200 bytes because qualified names are kept (owner, 2026-12-07).

**One timing run at a time on a machine.** Sub0Perf's machine lease keeps Canvas's timing from overlapping another repository's runs or an inference run that
holds the lease shared. A refused command names the holder and what frees it; deterministic metrics and the smoke run take no lease.

| Timing entry point | Takes the lease |
|---|---|
| `_json`, `_runs`, `_check`, `_compare`, `_baseline` and profiling targets; module benchmark gates; `ctest --preset timing`'s benchmark run; the pre-push gate; the full tier's `perf` step | yes, in Sub0Perf's commands. `_check` and `_baseline` first run `_runs`. |
| Optional post-build timing (`SUB0PERF_ON_BUILD`) | yes, through Sub0Perf's `auto` command |
| `ctest --preset timing`'s K0 run and the `Sub0Canvas_Wasm_bench` target | yes, through `bench_check.py timed-exec` (CMakeLists.txt) when Sub0Perf is configured |
| By hand: `node tools/k0/run.mjs`, `node wasm/browser.mjs`, `node wasm/bench.mjs`, `Sub0Canvas_Bench` itself | **no**. Prefix the command with `python <Sub0Perf>/tools/perf/bench_check.py timed-exec --`, with `SUB0PERF_PLATFORM_DIR` set (a build directory records both in `sub0perf_tooling_dir.txt` and `sub0perf_platform_dir.txt`) |

[Issue #17](https://github.com/CraigHutchinson/Sub0Canvas/issues/17) tracks receiving this scheduling workflow in Canvas. Direct invocations still need the explicit wrapper; K0 and Wasm CMake paths can also fall back to unwrapped commands if Sub0Perf tooling is unavailable. Sub0Perf tests the common lease's busy and release paths, but a Canvas receiving test must still demonstrate that a shared inference holder blocks Canvas timing, that timing is admitted after release, and that deterministic metrics and smoke remain available during contention. Keep the accepted metric spec and baselines unchanged for that proof.

```bash
export SUB0PERF_OUTPUT=brief                           # one verdict line per command (the improve loop is Sub0Perf docs/PERF_LOOP.md)
ctest --preset quick                                    # includes the metrics and the smoke run
cmake --build build/default --target Sub0Canvas_Bench_check        # timing: interleaved rounds, judged against this host's baseline (mains power only)
cmake --build build/default --target Sub0Canvas_Bench_compare      # A/B against the previous build, after a change
SUB0PERF_REASON="why" cmake --build build/default --target Sub0Canvas_Bench_metrics_accept   # a deliberate change of a metric (logged in perf/metrics.json)
```

To keep the pre-push performance gate off in a clone, configure with `-DSUB0PERF_GIT_HOOKS=OFF` (Sub0Perf's switch; the default is `AUTO`, as above). The baseline file is named by the platform's specification, never the machine's name (`perf/baselines/windows-x64-intel-core-ultra-9-275hx-24t.json`, from `tools/platform-id.mjs`; `SUB0PERF_HOST`, an environment variable or `-D`, names another; a build directory configured before 2026-11-30 keeps its old name until `cmake -U SUB0PERF_HOST`). Baselines are recorded from the main checkout and committed: each is the log of the timings accepted for that platform, with reasons, and compares with nothing recorded elsewhere. A file does not record the compiler, so rebase it deliberately when the build directory's toolchain changes ([DECISIONS.md](DECISIONS.md) section 9). Where this platform has a committed baseline the configure turns the pre-push gate on and records its configuration (`.git/sub0perf/config.json`), once per clone; with no baseline it stays off. A change to a deterministic fact (a metric) is made deliberately with the `_metrics_accept` target and a reason.

## Traps (read before writing tests, generators or benchmarks)

1. **gcc 14 `-Werror` and temporaries.** `CHECK_EQ` binds references (`auto&& _a = (a)`), so `f()[0]`, `names().front()` and `string_view{temp}` dangle: name the value first. Range-for over simdjson temporaries fails too: the tests use the by-value
   `objectOf`/`arrayOf`. There is no local gcc 14; the hosted smoke run is the check.
2. **Evaluation order is unspecified**: gcc and the Windows toolchains evaluate call arguments right to left, Linux clang left to right. Never put two generator draws, or a read and a write of one variable, in one argument list or operator chain
   ([MOCK_SQUAD.md](MOCK_SQUAD.md) section 8). `tools/check_cxx_rules.cmake` checks the common shapes (per statement), not every shape.
3. **A test that builds temporary git repositories must not inherit the hook's `GIT_DIR`** (`test_viewer` unsets it); otherwise the repository it builds is the clone's own.
4. **A benchmark row times the operation, not the setup.** A row that timed an empty call (`session replay`) stalled the gate for 70 minutes. A new row has no baseline, so the gate cannot judge it until a deliberate re-baseline.
5. **MinGW**: its `libstdc++` DLL and a replaced `operator new` in the executable corrupt the heap (0xC0000374), so the benchmark links the runtime statically there. Allocation counts differ by up to 2x between GCC's standard library and MSVC's, so
   their ceilings are wide and exact only for what is machine-independent. A row over heavy-tailed inputs (commit sizes) times whole laps of a fixed stream (the incremental row went from 92% noisy to 1-7% that way).
6. **Work in your own full clone**, never a linked worktree and never a checkout another session holds (a push from a linked worktree once left the shared checkout with `core.bare=true`); the pre-push gate reads that clone's own `.git/sub0perf`.

## The toolchain floor

gcc 14 (Linux CI, `-Werror`), clang 19 with libstdc++ (Linux CI), MinGW gcc 16 (the owner's machine), clang 22 (Windows). Available on all four: `print`/`println`, `ranges::to`, `enumerate`, `zip`, `to_underlying`, `unreachable`, `expected`,
`move_only_function`. **Not** on gcc 14 or clang 19 with libstdc++ 14: `flat_map`/`flat_set` and `mdspan` (libstdc++ 15 and later), so they stay unused until the floor rises, then guarded by `__cpp_lib_flat_map`; `std::generator` is partial on clang 19.

Those four are the combinations exercised, which is not quite the same as a declared support floor for each compiler:

* **GCC** is the one stated floor: 14 or newer, because `std::println` needs `<print>`, which libstdc++ provides from 14.
* **Clang** builds only when paired with libstdc++ 14 or newer headers. The pairing is the requirement, not the Clang version on its own: `<print>` and the other C++23 library features above come from the standard-library headers Clang finds, so a new Clang pointed at libstdc++ 13 headers (or at no libstdc++ headers) fails, and the headers have to be installed alongside Clang. Configure it explicitly, in a fresh build directory: `cmake --preset default -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++`. Whether clang 19 is the declared floor or merely the version Linux CI happens to run is not yet decided; 19 (Linux) and 22 (Windows) are the versions exercised.
* **libc++** is used by no build leg, hosted or local, so it is not a tested configuration; whether it is unsupported or merely untested is not yet decided. Apple's libc++ is known to lack `std::views::enumerate` (see "Legs outside the full tier" below).
* **MSVC** is supported locally and its `/W3 /WX` warning set is in the build, but the shared workflow's MSVC leg remains off (`.github/workflows/ci-full.yml`), the only hosted run on record is the one-off `windows-2022` pass for v0.5.0 below, and no minimum MSVC version and no MSVC configure command are stated anywhere yet.
* **MinGW** is the Windows toolchain of the hosted full tier (MSYS2 UCRT64, `windows-toolchain: mingw-ucrt`) and of the owner's machine (gcc 16); its `bin` directory must be first on `PATH`, for the reason the gate below exists.
* **macOS / AppleClang** does not build yet (Linux-only POSIX sources in Sub0Platform, and the missing `enumerate` above), even though the gate below includes AppleClang in its compiler list. Inclusion in that list is not a claim that macOS builds.

**Nothing enforces this floor.** There is no `CMAKE_CXX_COMPILER_VERSION` check anywhere in the CMake, and [BACKLOG.md](BACKLOG.md) records the same gap ("No CMake code checks the GCC 14 floor"). The one gate that exists, `sub0canvas_toolchain_check` (`cmake/toolchain_gate.cmake`, running `cmake/toolchain_probe.cmake`), is a runnability probe, not a version check: at build time it compiles one trivial C and one trivial C++ file with the configured compilers and fails, naming the compiler's `bin` directory, when either cannot run its back end — the MSYS2 failure where `cc1`/`cc1plus` cannot load their DLLs because that directory is not on `PATH`. It applies only when both compilers are GNU, Clang or AppleClang; MSVC (and any other driver) is exempt and gets no probe at all. So a compiler below the floor, or a Clang paired with too-old libstdc++ headers, passes configure and passes the probe, and the first sign of trouble is a compile error on `<print>` or another missing C++23 feature.

Hot paths measured by the performance gate (the JSON writers, projection, event and store snapshots, claims, query, view, session, resolver, inbox, the `BlockIndex` update path, the corpus emission order) are not rewritten with views or ranges
without an interleaved A/B on a quiet machine, and the byte-exact writers never; public `std::function` signatures (`Clock`, `Reducer`) stay (`move_only_function` would make `Store` non-copyable for every consumer). The determinism rules are enforced
by `tools/check_cxx_rules.cmake` (AGENTS.md, "Code style"). `tools/check_one_account.cmake` guards the one format, the one home of each shared helper and the removed
symbols; each of its rules was seen to fail on a broken copy of the tree when it was written (2026-11-30).

## What a push waits for (the gate's cost, static audit of 2026-11-24)

The hook configures, builds and runs the quick tier under Sub0Perf's shared machine lease (`bench_check.py lease run`), eight tests at a time; a wait says
who holds the machine and exits 75 when it gives up. The performance gate takes the lease itself, alone.

The unit tests are not the cost: every smoke test takes milliseconds (the slowest, `test_viewer`, about 70 ms). A push waits for the build and the performance gate. Sub0Perf's quick level has a 90 s budget, but a regression is confirmed in full even if that
overruns it (4 more rounds), and every round of a 1e5-line row rebuilds its corpus; the heavy rows are history replay (485 ms per iteration), claims replay 1e5 (278 ms), store replay 1e5 (104 ms), revive scan 1e5 (79 ms) and the cold index builds, so a push that
trips a confirmation takes tens of minutes. The other side, at this audit: the baseline lacked the rows added since its last re-record (the S1 `query` rows and others), so the gate could not judge them; they have since been added ([Baseline coverage](#baseline-coverage-2026-11-30)).
`layeredJson`, `snapshotJson` and the events page share the JSON writer, so one regression shows in all three and pays three confirmations. The deterministic metrics (`perf/metrics.json`, about 150 rows) already catch format and size drift in
under a second and need no change.

| move | rows or tests | why |
|---|---|---|
| keep in pre-push | all `smoke` tests; the metrics; the 2 controls; one row per layer under about 20 ms: `applyReply 10 ops`, `store emit 1e4`, `layeredJson 1 turn 2e4`, `foldRegions C++ 1e5`, `index warm resolve`, `inbox read warm`, `claims lookup 1e3 at 1e3` | cheap, wide, each guards a different layer |
| move to the release tier | the three 200-commit history rows, `claims replay 1e5`, `store replay 1e5`, `revive scan 1e5`, `inbox cold read 1e5`, `index cold build 1e5`, `layeredJson 8 turns` | seconds per round; a regression shows in the cheaper sibling rows first |
| added (small, fast) | 1e3-line cold index, replay and revive rows | the same regressions in milliseconds |
| added (small, fast) | 2e3-line `blocks` and `events` pages | query regressions at smaller scale |
| add (test) | a `test_gate_rows` check that every timing row names its tier and that the pre-push set stays under a stated predicted cost | keeps the split from drifting |

Rule: nothing is demoted without a sibling that catches the same regression at lower cost, and every demoted row still runs in the full tier. What needs Sub0Perf (to raise there, not build here): a per-row tier declaration in the benchmark metadata, so the
split is data and not a `--filter` in a hook; a way to give the gate rows it must measure (the changed modules' rows, `cmake/modules.cmake`); a corpus cache across rounds; a cap on confirmation wall-clock for the quick level, with the rest deferred to the full tier and reported; parallel rows. The open steps are in [BACKLOG.md](BACKLOG.md).

### Baseline coverage (2026-11-30)

The `windows-x64-intel-core-ultra-9-275hx-24t` baseline holds 65 of the 69 timing rows, and 2 pairs. The 34 rows it lacked were added from two full runs pooled to 10 rounds; no earlier value moved
(the file's `accepted` log). The gate measures these four and does not judge them:

| row | why it is left out |
|---|---|
| `query setup, the served 1e5-line corpus (documents only)` | the row times an empty call (about 0.05 ns): its work runs once ([trap 4](#traps-read-before-writing-tests-generators-or-benchmarks)) |
| `query blocks of the largest file 1e5 lines` | noisy: 5.5% spread over the 10 rounds, limit 5% |
| `query layer page of 50 at item 4,000` | noisy: 7.3% over the 10 rounds, flagged in both runs |
| `block table decode, one row` | two timing levels (about 38 and 44 ns) over the 10 rounds |

Some added rows sit near the limit: eight were flagged noisy or bimodal in one or both five-round runs and were steady over the pooled 10. In the area gate run that followed,
`query events page of 200` and `query viewer store poll, one new event` were inconclusive (7.0%).
Many rows that were already in the baseline now measure far faster than their recorded values (the first run read 12 as improved, by 12% to 97%), so for those the gate passes a
slowdown that stays under the old value. Moving them is a separate, deliberate `accept`.

### Small and large backend rows

The 1,000-line cold index, 20-commit replay and revive pair are fast counterparts to the existing larger timing rows. The replay reports the
root plus 20 commits. The revive pair times the retired index copy separately so its cost can be told apart from the update.

The binary rows time one live block and 4,800 live blocks from a prepared index. Encoding returns the bytes. Decoding consumes bytes prepared
before timing and returns borrowed strings plus row storage. Neither measures Git, provider discovery or JSON output. The Sub0Perf metrics gate checks the
encoded byte counts, decoded row counts and allocation ceilings. The decode ceiling is independent of the number of rows.

Sub0Perf also runs the timing gate for pre-push and the local full performance tier. For a focused local sample, use `run --filter 'block table'` or
`run --filter '1e3 lines'` with the benchmark executable and a samples file. The runner interleaves rows and checks machine conditions.
Host timing comparisons cover the new rows once that host has a steady baseline for them. Per-row quick/full selection and moving the
larger rows to the full tier still depend on Sub0Perf's tier metadata.

The [native block-table protocol](NATIVE_PROTOCOL.md) adds the native encode, validated open and full traversal rows at both scales. The
portable full traversal is the control. The quick gate checks encoded sizes, equivalent row traversal and zero allocations in the native reader.
The separate-process receiving test runs in the viewer test suite.

### Viewer performance and receiving tests

| Viewer path | Evidence today | Check at the receiving slice |
|---|---|---|
| Browse a static snapshot | K0 measures tree expansion, file opens, block selection, turn changes, layer navigation and filtering at both reference scales. Each sample requires the expected rendered state after the interaction. The Node suite checks history, anchors and snapshot loading. | V1a measures bounded tree and outline windows at the same scale, including the retained selection when a range beyond it changes. |
| Open file text by content id | Sub0Perf checks response bytes and visits for a cached id and a first 4 KiB chunk. The query contract checks that the cached revision stays usable while a newer revision still returns its text. | V1a measures cached and fetched open-to-paint separately. Run the same revision and scope checks through the Web transport and an in-process native caller. |
| Follow index and review activity | Sub0Perf checks a ten-entry index event page, store polls at and just behind the tip, and a poll that examines 256 of 8,192 hidden records and emits zero. The query contract covers reconnecting from a checkpoint and advancing through byte-bounded or fully withheld pages. The caught-up reply budget is 300 bytes with a one-writer frontier receipt, up from 250 bytes for offsets. | V1a plus Fabric W4 measures peer-event-to-paint and checks that a slow reader can recover without duplicate patches or moving the active selection. |
| Review, edit and validate | The current model tests cover anchor fan-out, linked previews and history. The backend session tests cover pinned views, refresh forms and guarded edits. | V1–V3 run a real review round covering comment, reply, resolve, reconnect and guarded edit. V4–V5 add checks and a second actor. Follow the receiving cases in [the coverage brief](sessions/cpp-coverage-follow-up.md). |

The six Sub0Perf rows share the `query viewer` filter. Their deterministic limits run in every tier. Host baselines enable timing comparisons.
The browser still measures input to paint through K0. It does not exercise the planned transport or native view.

## Which rungs a change needs

Which tests and benchmark rows that is follows from the modules touched ([Area gates](#area-gates)).

| change | L0 | L1 | L2 | L3 | L4 |
|---|---|---|---|---|---|
| a rendering a model sees (`layerSummary`, `layerInline`, folded views) | yes | yes | if a scenario covers it | no | tests, and a tier 0 A/B (5 runs per arm, an off arm) |
| identity rules or thresholds | yes | yes (events byte-identical, or the diff reviewed) | yes (git history scenarios) | yes | tests; tier 0 A/B if issues move |
| index internals (storage, caching, sketches) | yes | yes (byte-identical) | yes | **yes** | tests |
| the format (`layered-doc-1`) | yes | yes (both sides) | no | no | tests; the viewer reads the new fields |
| the store, events, subscriptions, claims (B1-B3) | yes | yes | yes (a recorded workflow) | when sharding (S4) | tests, then the squad's use (BACKBONE.md section 8) |
| an adapter (git, GitHub) | yes | no | **yes** (captured data, hand-checked truth) | for history replay | none until the squad consumes it |
| the viewer | `npm test` | yes | no | no | no |

## C++ coverage audit (2026-11-28)

The baseline is `70fd01d`. All 28 tests in the local full tier passed, including the Node tests with the Git CLI built, the embedded mock consumer and
the deterministic metric gate. The full tier excludes timing. It does not establish coverage on every compiler or verify the real Sub0Squad integration.

### Instrumented reach

The separate GCC 15.2 Release coverage build passed its 25 tests, including the viewer invoking the instrumented CLI. Across all 24
`.cpp` files in `lib/src` and `app`, gcov reported 6,049 of 6,228 executable lines (97.1%) and 8,863 of 12,537 non-exception branches
(70.7%) reached. Headers, dependencies, test and benchmark sources, and the separate mock consumer run are outside this measurement.
These are compiler-reported execution counts. They say where tests ran and do not establish that the result was checked.

| Source | Lines reached | Non-exception branches reached |
|---|---:|---:|
| `session.cpp` | 95.9% | 55.7% |
| `file_log.cpp` | 97.2% | 63.3% |
| `git_source.cpp` | 99.1% | 64.5% |
| `canvas.cpp` | 92.1% | 64.9% |
| `claims.cpp` | 95.3% | 66.1% |
| `edits.cpp` | 98.8% | 66.3% |

### Current contracts exercised

| Area | Existing evidence | Missing or weaker evidence |
|---|---|---|
| Canvas, edit protocol and turn control | `test_canvas_model` compares transactions against an independent sequence model. `test_replies` and `test_turn_control` use recorded worker output. `test_edits` now includes more than one prior shift and a real overlap. | Strict parsing of out-of-range or partially valid line numbers across READ and EDIT forms. |
| Outlines, block identity, binary table | `test_blocks`, `test_folding`, `test_block_index`, `test_doc_layers` and `test_block_table` check provider examples, identity, native rows and truncation. A custom provider's nested output goes through replay. The Git CLI compares live rows in JSON and binary. | One independent conformance corpus per declared language. The binary format has no independent golden file covering all fields and invalid header values. Provider kinds and parent relationships are absent from the native and binary block projections. |
| Git source, history, hunks and anchors | Captured Git plumbing and the recreated repository share hand-checked truth. Tests include shallow and partial clones, mutable refs and pinned text, hunk accounting and bounded snapshots. | Check identities on real histories across branch merge bases. Check renamed files, Unicode paths and missing objects together. A binary block table comparison proves projection parity, not a restorable checkpoint or an independent history oracle. |
| Events, persistence and store | `test_store` checks reordered folds, core checkpoints and replay. `test_file_log` checks normal append, torn tails and corrupt whole lines. | Durable failure propagation through the store, successive checkpoint intervals for extension reducers, and independent source positions when logs are merged. |
| Claims, inboxes and pinned views | Unit tests plus the embedded mock prove normal claim conflicts, carried claims, isolated scratch, replay and rebasing. Inbox tests prove monotone acknowledgement for the single-writer case. | Replacement of an exclusive claim on a merged target, acknowledgement after a late event and a guarded land after losing authority. Restore must preserve extensions or refuse an incomplete checkpoint. |
| Query and viewer projection | `test_query` reads fixture pages through `query-1` and compares the bundle projection. Node tests cover the current snapshot viewer. The K0 harness measures the current browser interactions. | Visibility across both item and event projections, paging against a changing log, reconnect, and the real authoring workflow. No native GUI consumer has been exercised. |
| Scale and toolchains | Generated truth, the 10^5-line corpus, and deterministic limits cover cost and identity on one profile. Existing workflows define other toolchain legs. | A full sanitizer pass, the other release platforms, profile B and the 10^7 and streamed 10^9 cases remain unproved here. |

### Findings to turn into regression tests

| Priority | Finding | Receiving check |
|---|---|---|
| P1 | [Store::putLayer](../lib/src/store.cpp#L741) dereferences the lookup after emitting a put. The core reducer declines an empty layer name and creates no item, leaving the lookup null for a new key. | Reject invalid layer names at the API boundary. An invalid batch returns a rejection and leaves both the store and the log unchanged. |
| P1 before public transport | [The store event query](../lib/src/query.cpp#L691) sends raw payloads. The item query filters private tags, but a private item's title and detail can still appear in the raw put event. [Store snapshots](../lib/src/store.cpp#L911) also carry link targets without applying visibility to the target. | With a public item linked to a private item, compare the public response and sync output with and without the private item. Include raw events, link targets and counts. Specify a separate authorization boundary for raw replay. |
| P1 before durable authoring | [Store::append](../lib/src/store.cpp#L611) folds before calling a void-returning sink. [FileLog::append](../app/file_log.cpp#L156) can fail and retain only an out-of-band error. A caller may observe success and then lose the accepted change on restart. | Inject a failed append. Define whether the mutation is refused, retried or explicitly volatile. Never acknowledge a durable write that cannot be recovered. Replay after the failure and after retry. |
| P1 before shared edit authority | [A block carry](../lib/src/claims.cpp#L360) moves claims onto a survivor without reconciling two exclusive holders. [The existing test](../lib/tests/test_claims.cpp#L241) deliberately expects two live claims, contrary to R-BB-6 if exclusivity is meant to survive a merge. | Agree on the authority rule. Exercise two held targets merging and two disconnected writers attempting the same target. Test the guarded write after one loses authority. |
| P2 before live deltas | [The raw query cursor](../lib/src/query.cpp#L691) is an offset into a log that [Store::merge](../lib/src/store.cpp#L646) can reorder. [The inbox cursor](../lib/src/inbox.cpp#L402) is a Lamport watermark, and the backbone already documents that late events can fall behind it. | Acknowledge a page, merge a lower-order or equal-clock event, then resume and restart. Every eligible event is delivered once, or the consumer receives a reset with a documented recovery path. |
| P2 | [The line edit parser](../lib/src/canvas.cpp#L325) and [READ parser](../lib/src/outline.cpp#L250) use `atoi`. A numeric prefix can be accepted with trailing junk, and an out-of-range conversion has undefined behavior. | Put a valid edit beside an invalid number in one reply. Reject the reply without a mutation. Check boundaries and missing range ends in both protocols. |

## Scale-run minimums

A scale run of the viewer is only evidence when the bundle is representative. `tools/scale-check.mjs BUNDLE` fails a bundle below one working week of a busy subtree: at least 20 turns, 1,000 files and 10,000 blocks at the last turn, one commits item per turn, and a viewer that opens on the latest turn (a missing `turn` parameter once opened every snapshot on its base commit). Run it on a locally made bundle before reading any timing from it (`sub0canvas snapshot --history 21 --max-files 1500 -- <subtrees>`); the unit test pins the gate on this repository's own history with smaller counts.

## Legs outside the full tier

The hosted full tier is Linux GCC and Clang and Windows MinGW. Three more legs were run once, from a throwaway branch, for v0.5.0 (2026-11-30):

* **MSVC** (`windows-2022`, the shared workflow's `windows-toolchain: msvc`): passed.
* **ASan and UBSan** (Linux GCC 14): `cmake --preset ci-asan`, then `cmake --build --preset ci-asan` and `ctest --preset ci-asan`. Passed after two fixes: a response freed under a range-for in
  `test_query` (GCC 14 ends such a temporary early), and the benchmark's counting allocator missing the `nothrow` forms. The preset keeps GCC's `maybe-uninitialized` from being an error: with ASan it
  fires falsely inside `std::regex`.
* **macOS** (`macos-15`, Apple Clang): **does not build.** Sub0Platform's POSIX sources are Linux-only (`pipe2`, `accept4`, `sys/epoll.h`, `sys/prctl.h`, `st_mtim`, `fdatasync`, `ucred`, `O_PATH`), and
  `std::views::enumerate` (`app/sub0canvas.cpp`, `test_block_index`) is missing from Apple's libc++. No test ran there. The shared workflow's `macos-14` runner label is no longer served.
