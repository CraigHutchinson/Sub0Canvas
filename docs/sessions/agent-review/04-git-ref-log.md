# Follow-up session: git-ref segments

Backlog: items 7 and 6 (W6). Design: [AGENT_REVIEW.md](../../AGENT_REVIEW.md) sections 4 and 5; [DECISIONS.md](../../DECISIONS.md) sections 2 and 10. Package 04 of
[the agent review work](README.md). Needs package 03 and the owner's answer to question 1 there.

## Goal
The git-ref backend of the event log: one segment per writer, one commit per batch, no network.

## Left
Read first: `app/git_source.{hpp,cpp}` (`runGit` builds a shell command and refuses unsafe characters; `popen` is one-directional, so standard input goes through a
temporary file; on Windows it runs through `cmd.exe`, where `^` and quoting differ); `lib/tests/test_git_source.cpp`; package 03's codec and contract suite;
Sub0Platform's `sub0platform/file.hpp` (`FileLock`); the Sub0Platform fetch in `CMakeLists.txt` (today inside the testing block) and `cmake/sub0_deps_pinned.cmake`.

* `app/git_ref_log.{hpp,cpp}`: `GitRefSegment : Log` for one ref, `appendBatch` being a commit plus a compare-and-swap; `GitRefDocument`, which lists both namespaces
  and replays every segment into a `Store`; the name encoding; the git common directory; the clone id.
* Link Sub0Platform into `sub0canvas_io` at the pinned ref (DECISIONS section 7: tools use it, the library never does). Check that an embedding consumer that leaves
  `SUB0CANVAS_BUILD_IO` off gains no dependency (`consumer/mock_squad`).
* Every argument, ref names included, passes safely through the runner on both shells.

## Done means
`test_git_ref_log` (label smoke) passes the contract suite and shows that:
* each append's parent is the previous tip, and a ref moved by someone else makes the append fail and loses nothing;
* names with `/`, upper case and `_` neither collide nor nest;
* every event survives `git gc --prune=now`;
* a push to a local bare repository **without force**, then a fetch into a second clone, gives equal events, and the shared refspec matches no private ref.

Before it writes any ref the test asserts that `git rev-parse --absolute-git-dir` is inside its own temporary directory: that directory may sit inside this
checkout, so a failed `git init` would otherwise write to the real repository. CI smoke passes on every leg.

## Environment and constraints
[AGENTS.md](../../../AGENTS.md). Out of scope: fetching or pushing from the tool; libgit2; the command line.
