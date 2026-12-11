# Clean-room documentation

A second, from-scratch description of Sub0Canvas, written one **block** at a time. It sits beside the working docs (`docs/*.md`) and does not edit them.
When a block here is complete and checked against the code, the old text it replaces is removed (the ledger in each block says which, and when).

## Why

The working docs grew with the work: design notes, briefs, decisions, status and consumer guidance share files, and the same fact lives in several places.
A reader cannot tell what is promised, what is merely built, and what is only planned. This tree separates those, one block at a time.

## Rules

1. **Written from the code and the contract, not copied from the old docs.** Old docs are sources to read and reconcile, never text to paste.
   Where they disagree with the code, the block says so (in its provenance file) and follows the code.
2. **Each fact has one home.** The spec holds what is promised, the design holds why, the plan holds what is left, the consumer guide holds how to use it. Others link.
3. **Every claim is marked** *specified* (the contract), *built* (the code does it, with the test that shows it), or *planned* (not built). No unmarked claims.
4. **No history in a block.** Nothing says "now", "previously" or "newly". History is `git log`. A decision's reasoning stays, its story does not.
5. **Legacy goes when migrated.** A block's provenance file lists every old source it covers and the exact removal that becomes allowed once the block is accepted.
   Nothing is deleted in the same change that writes the block; deleting is a separate, reviewed step.
6. **Consumers see only the consumer guide and the spec.** They never need the design or the plan.

## A block

A block is one directory with the same six files ([BLOCK_TEMPLATE.md](BLOCK_TEMPLATE.md)):

| file | answers | reader |
|---|---|---|
| `README.md` | what is it, where does it stand, where is each part | everyone |
| `spec.md` | what exactly is promised (normative) | consumers, implementers |
| `consumer.md` | how do I use it, with worked examples | consumers |
| `design.md` | how is it built, why, and its limits | maintainers |
| `plan.md` | what is left, in order, with the test that proves each item | maintainers |
| `provenance.md` | which old sources it covers, conflicts found, what may be removed | maintainers, reviewers |

## Blocks

The full list of 22 blocks, their code, sources and order is [BLOCK_MAP.md](BLOCK_MAP.md); how each is captured is [WORKFLOW.md](WORKFLOW.md).

| block | what it covers |
|---|---|
| [layer-item](layer-item/README.md) (B2) | the item and its JSON forms |
| [block-discovery](block-discovery/README.md) (B3) | Tree-sitter reading, detection, and the identity setting |
| [block-identity](block-identity/README.md) (B4) | ids that follow blocks through edits, changed lines, bodies by content |
| [provider-seam](provider-seam/README.md) (B17) | what a source supplies to the viewer, and the page's half of a command |
| [views-and-extensions](views-and-extensions/README.md) (B18) | pages, panels and drawn views as data; the pilot of this structure |

Each block's state and the order of capture are in [BLOCK_MAP.md](BLOCK_MAP.md) sections 2 and 4.

## Acceptance of a block

A block is accepted when: every spec statement is marked and every *built* mark names a test that passes; the provenance ledger has no uncovered source section;
the consumer guide's examples run (they are the fixtures or a test); and a reader who has not seen the old docs can use the block from `consumer.md` alone.
