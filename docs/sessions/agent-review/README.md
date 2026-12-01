# Agent review: the work packages

The agent half of the V2 slice ([AUTHORING.md](../../AUTHORING.md) section 7): an agent takes part in a review round through `sub0canvas review`, over a log kept in
git refs. Backlog item 7. The shared contracts are in [AGENT_REVIEW.md](../../AGENT_REVIEW.md) and the decisions in [DECISIONS.md](../../DECISIONS.md) section 10;
a package brief says what to read, change and prove, and repeats neither.

Start one with: "Read `docs/sessions/agent-review/<file>.md` and do it." Each package is one change, green on `ctest --preset quick`, useful or inert on its own.
[sessions/README.md](../README.md) gives the workflow. A finished package has its brief deleted and its row removed in the same change.

| package | needs | model |
|---|---|---|
| [03-log-contract.md](03-log-contract.md): `FileLog` on the shared codec and the atomic batch | none | Sonnet |
| [05-review-commands.md](05-review-commands.md): the review cost metrics | none | Sonnet |
| [06-review-cli.md](06-review-cli.md): block ids in anchors, and a real round on this repository | none | Sonnet |
| [08-cross-device-round.md](08-cross-device-round.md): the round across two clones | 06 | Sonnet, with the owner |

The numbers are names, not the order; 01, 02, 04 and 07 are done. The contracts are Sub0Fabric's, and its [adoption plan](https://github.com/CraigHutchinson/Sub0Fabric/blob/main/docs/BACKLOG.md) holds the
packages of the whole family, with their owners: 01, 03, 04, 05 and 07 here are its A1, A2, A3, A4 and A5. The contract suite did not need its P1 (one Sub0Platform
tag across the family): the tests compile Fabric's pure sources and link nothing else of it. P1 is still needed before Sub0Canvas links Fabric. Haiku does the
gathering inside any package (finding call sites, listing tests).

## Open choices

No package waits for an answer. The git-ref log's first home, the document name and pushing annotation refs are provisional, with their arms and
what would settle them in [DECISIONS.md](../../DECISIONS.md) section 9; a package that produces that evidence records it there.

## Order of the slices

This work runs ahead of V1a and V1 (the live page and its server): [AUTHORING.md](../../AUTHORING.md) section 3 already lets the command line open the log itself when
no server runs. `serve` then wraps the same `ReviewCommands` handler. The V2 acceptance round, with the owner commenting in the viewer, stays after V1.
