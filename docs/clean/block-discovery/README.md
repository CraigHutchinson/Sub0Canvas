# Block: block discovery

Finds the blocks of a file in any language, using Tree-sitter grammars behind one seam, and holds the document setting that says which of those blocks
carry identity.

**Contracts:** `Languages` and `OutlineProvider` (`blocks.hpp`), provider names with versions, the `identity` setting of `.sub0canvas/config.json`.
**Rules:** every rule in the [spec](spec.md) is built and tested.

| file | what it holds |
|---|---|
| [spec.md](spec.md) | the promise, as numbered rules |
| [consumer.md](consumer.md) | setting identities, reading names, marking regions, calling and extending it, diagnosing it |
| [design.md](design.md) | parts, data flow, decisions, costs |
| [plan.md](plan.md) | open work |
| [provenance.md](provenance.md) | old sources covered, conflicts, removal ledger |

## Known issues

* Whole-line edit certification currently covers Markdown sections and eligible C/C++ functions ([spec](spec.md#1-vocabulary)).
* **Two grammar limits:** a one-line Kotlin type body reads as damaged, and `.mm` files are read without their C++ ([spec](spec.md) section 11).
* **A snapshot chooses files by path** unless `snapshot.contentLanguages` says otherwise, so a language that only the content shows is not taken in by default (spec S54); only extensionless files can be asked for.
* **No size or time budget** is stated for outlining a file, and nothing is cached by content, so long histories read slowly (P8).
* **Not shown to be correct across languages:** there is no conformance corpus or linearity check (P1, P3).

**Owns (code):** the `blocks` module (`lib/src/blocks.cpp`, the providers, `markers.cpp`, `names.cpp` and their headers), `treesitter/`, `app/document_config.cpp`, `app/names.cpp`.
**Owns (setting):** `identity` in `.sub0canvas/config.json`; what a change of it does (spec section 7).
**Tests:** `test_blocks`, `test_treesitter`, and the cases keyed in the spec.
**Depends on:** the foundations block. **Used by:** [block identity](../block-identity/README.md) (how ids follow edits); folding and the Git readers, not captured here.
