# Block: block discovery

Finds the blocks of a file in any language, using Tree-sitter grammars behind one seam, and holds the document setting that says which of those blocks
carry identity.

**Contracts:** `Languages` and `OutlineProvider` (`blocks.hpp`), provider names with versions, the `identity` setting of `.sub0canvas/config.json`.
**Status:** accepted. Every rule in the [spec](spec.md) is built; those marked `built, no test` are listed in [plan](plan.md) P2.

| file | what it holds |
|---|---|
| [spec.md](spec.md) | the promise, as numbered rules |
| [consumer.md](consumer.md) | setting identities, reading names, marking regions, calling and extending it, diagnosing it |
| [design.md](design.md) | parts, data flow, decisions, costs |
| [plan.md](plan.md) | open work |
| [provenance.md](provenance.md) | old sources covered, conflicts, removal ledger |

**Owns (code):** the `blocks` module (`lib/src/blocks.cpp`, the providers, `markers.cpp`, `names.cpp` and their headers), `treesitter/`, `app/document_config.cpp`, `app/names.cpp`.
**Owns (setting):** `identity` in `.sub0canvas/config.json`; what a change of it does (spec section 7).
**Tests:** `test_blocks`, `test_treesitter`, and the cases keyed in the spec.
**Depends on:** the foundations block. **Used by:** block identity (how ids follow edits), folding, the Git readers; none yet captured here.
