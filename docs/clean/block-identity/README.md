# Block: block identity

Gives each block of a document an id that follows it through edits, renames and moves, records what happened to it, and says which of its lines a change touched.

**Contracts:** `BlockIndex` (`block_index.hpp`), `parseHunks` and `mapHunks`, `BodyStore`; the `blocks`, `retired` and `events` members of `layered-doc-1`.
**Rules:** those of the [spec](spec.md) are built; those marked `built, no test` are in [plan](plan.md) P7.

| file | what it holds |
|---|---|
| [spec.md](spec.md) | the promise, as numbered rules |
| [consumer.md](consumer.md) | following blocks, reading history, hunks and bodies, diagnosing it |
| [design.md](design.md) | parts, data flow, decisions, costs |
| [plan.md](plan.md) | open work |
| [provenance.md](provenance.md) | old sources covered, conflicts, removal ledger |

## Known issues

* **Replays of different depth can give a block different ids:** one added before a short replay starts gets another id than in the whole history, and so does one in a file `--max-files` admits late ([plan](plan.md) P1).
* **Ids stored before this seeding differ.** A review anchor is found again by its revision and line; other stored ids are not (P1).
* **Ids do not outlive the process.** An index cannot be saved and loaded (P2).
* **A move can be lost** when the destination file is updated first, or grows less than the one the block left (P5).
* **A new function in the same file can take a deleted one's id**, and its items, by name and signature alone; across files a move whose body changed more than half is a new block. Neither can be told otherwise (P10).
* **Comments count as code** when bodies are compared, except `//` comments (P6).
* **Memory and scale:** 319 B a block against an aim of 200 B, and a merge check passes over every live block (P3).
* **Retired records and stored bodies only grow** (P4).
* **A changed file whose path git quotes** shows no changed lines (P8).
* **An id merged 16 times over** no longer resolves (P9).
* **A spacing-only change** is counted among the changed lines but shown on no block (P11).

**Owns (code):** the `identity` module (`lib/src/block_index.cpp`, `hunks.cpp`, `body_store.cpp`, `block_json.hpp` and their headers).
**Tests:** `test_block_index`, `test_corpus`, `test_hunks`, `test_body_store`, and the identity cases of `test_doc_layers` and `test/snapshot.test.js`.
**Depends on:** [block discovery](../block-discovery/README.md) and the foundations block. **Used by:** layers, anchors, the revision index; none yet captured here.
