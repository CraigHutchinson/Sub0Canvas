# Follow-up session: the git ref store

Backlog: items 7 and 6 (W6). Contract: Sub0Fabric [CONTRACTS.md](https://github.com/CraigHutchinson/Sub0Fabric/blob/main/docs/CONTRACTS.md) sections 3, 5 and 6, `fabric-ref-1` (its plan's A3). Design:
[AGENT_REVIEW.md](../../AGENT_REVIEW.md) sections 4 and 5; [DECISIONS.md](../../DECISIONS.md) sections 2, 10 and 11. Package 04 of [the agent review work](README.md).
Needs package 03.

## Goal
The `fabric-ref-1` backend of the event log: one stream per writer, one commit per batch, no network. It will move to Sub0Fabric, so it uses the record bytes and
the cursor of the contract and nothing of the Canvas core beyond the event codec.

## Left
Read first: `app/git_source.{hpp,cpp}` (`runGit` builds a shell command and refuses unsafe characters; `popen` is one-directional, so standard input goes through a
temporary file; on Windows it runs through `cmd.exe`, where `^` and quoting differ); `lib/tests/test_git_source.cpp`; package 03's codec and contract suite;
Sub0Platform's `sub0platform/file.hpp` (`FileLock`); the Sub0Platform fetch in `CMakeLists.txt` (today inside the testing block) and `cmake/sub0_deps_pinned.cmake`.

* `app/git_ref_log.{hpp,cpp}`: one stream per ref, `appendBatch` being a commit plus a compare-and-swap, read by `cursor-1`; in a file of its own,
  `GitRefDocument`, which holds what stays in Sub0Canvas: both stores, the consistent cut (C3), the replay into a `Store`, the git common directory, the clone id
  and the writer's lock.
* Link Sub0Platform into `sub0canvas_io` at the pinned ref (DECISIONS section 7: tools use it, the library never does). Check that an embedding consumer that leaves
  `SUB0CANVAS_BUILD_IO` off gains no dependency (`consumer/mock_squad`).
* Every argument, ref names included, passes safely through the runner on both shells.

## Done means
`test_git_ref_log` (label smoke) passes `checkLogContract` as a `whole` backend and `conformance/writer-names.json`, and shows that:
* each append's parent is the previous tip, and a ref moved by someone else makes the append fail and loses nothing;
* names with `/`, upper case and `_` neither collide nor nest, and git accepts every encoded name;
* a replay that meets a moving ref takes its cut again;
* every event survives `git gc --prune=now`;
* a push to a local bare repository **without force**, then a fetch into a second clone, gives equal events, and the shared refspec matches no private ref.

Before it writes any ref the test asserts that `git rev-parse --absolute-git-dir` is inside its own temporary directory: that directory may sit inside this
checkout, so a failed `git init` would otherwise write to the real repository. CI smoke passes on every leg.

## Environment and constraints
[AGENTS.md](../../../AGENTS.md). Out of scope: fetching or pushing from the tool; libgit2; the command line.
