# Agent review: the work packages

The agent half of the V2 slice ([AUTHORING.md](../../AUTHORING.md) section 7): an agent takes part in a review round through `sub0canvas review`, over a log kept in
git refs. Backlog item 7. The shared contracts are in [AGENT_REVIEW.md](../../AGENT_REVIEW.md) and the decisions in [DECISIONS.md](../../DECISIONS.md) section 10;
a package brief says what to read, change and prove, and repeats neither.

Start one with: "Read `docs/sessions/agent-review/<file>.md` and do it." Each package is one change, green on `ctest --preset quick`, useful or inert on its own.
[sessions/README.md](../README.md) gives the workflow. A finished package has its brief deleted and its row removed in the same change.

| package | needs | model |
|---|---|---|
| [01-cli-helpers.md](01-cli-helpers.md): shared command-line helpers | none | Sonnet |
| [02-library-seams.md](02-library-seams.md): `putItem`, public query and anchor JSON | none | Sonnet |
| [03-log-contract.md](03-log-contract.md): one log contract suite, one event codec | none | Sonnet |
| [04-git-ref-log.md](04-git-ref-log.md): git-ref segments | 03 | Opus designs and reviews, Sonnet builds |
| [05-review-commands.md](05-review-commands.md): the pure `review-1` handler | 02 | Sonnet, Opus reviews |
| [06-review-cli.md](06-review-cli.md): the command line and the round on one clone | 01, 04, 05 | Sonnet |
| [07-writer-cursors.md](07-writer-cursors.md): per-writer cursors | 05 | Opus designs and reviews, Sonnet builds |
| [08-cross-device-round.md](08-cross-device-round.md): the round across two clones | 06, 07 | Sonnet, with the owner |

01, 02 and 03 touch different files and can run in separate clones at the same time. Haiku does the gathering inside any package (finding call sites, listing tests).

## Open choices

No package waits for an answer. The git-ref log's first home, the document name and pushing annotation refs are provisional, with their arms and
what would settle them in [DECISIONS.md](../../DECISIONS.md) section 9; a package that produces that evidence records it there.

## Order of the slices

This work runs ahead of V1a and V1 (the live page and its server): [AUTHORING.md](../../AUTHORING.md) section 3 already lets the command line open the log itself when
no server runs. `serve` then wraps the same `ReviewCommands` handler. The V2 acceptance round, with the owner commenting in the viewer, stays after V1.
