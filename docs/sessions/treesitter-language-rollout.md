# Follow-up session on Tree-sitter language rollout

Backlog [Robust outlining](../BACKLOG.md#robust-outlining-python-first). Design [Block discovery](../BLOCK_DISCOVERY.md#45-tree-sitter-provider-rollout).

## Goal

Evaluate C++ next and establish a repeatable way to adopt Tree-sitter for additional languages. Each rollout supplies a pinned grammar and a language-specific mapping to Canvas block kinds, names and source spans. Use the existing language registry and keep the configured fallback for files without a registered grammar.

## Work

- Build the D1 conformance cases for C++ and use S3's real repositories to compare the candidate with `braces@5`. Check exact names and spans, templates, macros and conditional compilation, and recovery after partial edits.
- Replay representative edits and histories through the block index. Apply the provider migration rules in [Block discovery §4.6](../BLOCK_DISCOVERY.md#46-what-a-change-of-provider-does-to-identity), and account for any identities that change or disappear from the outline.
- Measure full-view latency on representative repositories alongside parser time. Exercise folding, symbol reads and symbol edits against the same outlines in Canvas and its consumer.

## Done means

Publish the comparison and the adoption decision. Switch a language's default once its conformance and recovery meet the existing provider's bar, its identity changes are accounted for, and the full-view latency meets the project's budget. Use the same criteria and S3 evidence to choose subsequent languages.

Each additional grammar download requires its own approval. Build supported grammars privately in Canvas and carry their notices.
