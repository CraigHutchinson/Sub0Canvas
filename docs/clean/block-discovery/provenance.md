# Provenance: block discovery

## 1. Sources covered

| source | used for | covered |
|---|---|---|
| `lib/include/sub0canvas/blocks.hpp`, `names.hpp`, `markers.hpp`, `cmake_syntax.hpp` | the interface and vocabulary | yes |
| `lib/src/blocks.cpp`, `names.cpp`, `markers.cpp`, `content_signs.hpp`, `treesitter_engine.hpp`, `outline_targets.hpp`, every `*_provider.cpp`, `shell_providers.cpp`, `document_providers.cpp` | every rule in the spec | yes |
| `treesitter/CMakeLists.txt`, `NOTICES.md` | grammar pins, the YAML correction | yes |
| `app/document_config.cpp`, the config reading of `snapshot`, `history`, `review` and browse | spec section 7 | yes (at the points of use) |
| `parseIdentityPolicy`, `setIdentityPolicy` and holding in `lib/src/block_index.cpp` | spec 7.1 and 7.3 only | partly: the rest of the file is block identity |
| T1 to T9 | the marks | yes, at the assertions cited |
| `docs/BLOCK_DISCOVERY.md` | reasons, measurements, planned work | sections 2.1 to 4.10 and 7.6 to 7.10; 7.1 to 7.5 skimmed (superseded evidence) |
| `docs/REQUIREMENTS.md` R-BLK-1 to 17 | status | yes |
| `docs/sessions/treesitter-language-rollout.md`, `docs/BACKLOG.md` "Robust outlining" | planned work | yes |

Not read: `docs/FOLDING.md` beyond the lines naming markers and names (the folding block).

## 2. Conflicts between sources and the code

| # | where | conflict | settled |
|---|---|---|---|
| C1 | `app/document_config` | the docs said an unusable setting fails at the tip; a file that was not valid JSON was silently read as no setting, which would hold every non-default block | fixed in this change: S47, T7 |
| C2 | `markers.hpp` | said wrong markers make the outline `partial`; the code sets `markerPartial` | comment fixed |
| C3 | `blocks.hpp` | spoke of "heuristic providers" that no longer exist | comment fixed; `OutlineSupport::legacy` stays for a consumer's own provider (block map D8) |
| C4 | BLOCK_DISCOVERY 4.1 | lists kinds (`module`, `constant`, `test`) and a pointer-form `qualifiedName` that no provider emits | the code; spec sections 2 and 5 |
| C5 | BLOCK_DISCOVERY 4.3, 4.4 | declarative and dedicated hand-written providers | replaced by grammars (design D1) |
| C6 | BLOCK_DISCOVERY 4.5 | says C and C++ providers are `@1` and that `braces@5` serves other languages | the code: `@2`, no hand-written reader |
| C7 | BLOCK_DISCOVERY 4.9 | says only Rust and TypeScript attributes are in the span, REQUIREMENTS R-BLK-6 says only Python decorators | both are partial truths; plan P4 |
| C8 | REQUIREMENTS R-BLK-1, R-BLK-3 | say "heuristic providers" and "providers are flat" | the code; to correct with plan P11 |
| C9 | REQUIREMENTS R-BLK-1 to 5 | cite `test_outline` | the tests are `test_blocks` and `test_treesitter` |

## 3. Gaps no source covers

* No stated size limit for a file to outline; only the engine's 2 GiB and the snapshot's `--max-file-bytes`.
* No rule for how long outlining may take; the benchmarks have rows but no budget.
* The compatibility promise of a provider version across releases is only the duty to raise it.

## 4. Removal ledger

Nothing is removed by this change. Once the block is **accepted**, each of these becomes removable in a separate reviewed change:

| old text | action | replaced by |
|---|---|---|
| `docs/BLOCK_DISCOVERY.md` sections 2, 4.1 to 4.5, 4.7, 4.9, 4.10, 6 | delete; retarget inbound links (code comments cite 4.1, 4.2, 4.7) | this block |
| `docs/BLOCK_DISCOVERY.md` section 3 (prior art) and 7 (evidence) | move to a dated research note or delete | design D1, D5 |
| `docs/BLOCK_DISCOVERY.md` 4.6 | **keep** until block identity is captured | the identity block |
| `docs/BLOCK_DISCOVERY.md` 4.8 (discovery in pieces), 5 (order of work) | delete | plan P9 |
| `docs/sessions/treesitter-language-rollout.md` | fold into plan P6 and the consumer guide section 5; keep the download approval where the owner rules are | plan.md |
| `docs/BACKLOG.md` "Robust outlining: one outliner" | replace with a pointer to the plan | plan.md |
| `docs/REQUIREMENTS.md` R-BLK evidence text | cite rule numbers | spec.md |
