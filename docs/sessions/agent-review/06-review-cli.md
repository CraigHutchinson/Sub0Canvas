# Follow-up session: `sub0canvas review`

Backlog: item 7. Design: [AGENT_REVIEW.md](../../AGENT_REVIEW.md) sections 3, 5 and 7. Package 06 of [the agent review work](README.md). Needs packages 04 and
05.

## Goal
The command line over the handler and the git-ref log, then one real review round on this repository, in one clone, with nothing pushed.

## Left
Read first: `app/cli_util.hpp` and the headers packages 04 and 05 made; `app/sub0canvas.cpp` (dispatch); `app/history.cpp` (a `RevisionIndex` built through `GitSource`);
`lib/include/sub0canvas/anchor.hpp` (`makeLineAnchor`); `lib/tests/test_git_source.cpp`.

* `app/review_cli.{hpp,cpp}`: argv to request, and `--stdin` for JSON lines. A mutating command takes the writer's lock (one, across both namespaces), replays both as one consistent cut, runs the handler over a store
  whose sink is a `MemoryLog`, then calls `appendBatch` per namespace (`sub.*` to the private one). A reading command takes no lock and writes nothing.
* `--anchor path:line` (design section 3), refusing a path with uncommitted changes.
* README: a short usage section. AGENT_REVIEW.md: "As built".

## Done means
`test_review_cli` (label smoke) runs the built executable on a temporary repository, with package 04's git-directory assertion: the round; a held lock (exit 1, naming
the lock); a usage error (exit 2); a dirty anchor path; one commit per command per namespace. Then steps 1-3 of the round in [AUTHORING.md](../../AUTHORING.md)
section 1 on this repository with `--local`, its cost and findings recorded in working notes ([sessions/README.md](../README.md)).

## Environment and constraints
[AGENTS.md](../../../AGENTS.md). Out of scope: push, fetch, the viewer.
