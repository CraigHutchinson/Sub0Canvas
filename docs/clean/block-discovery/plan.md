# Plan: block discovery

Open work only. Each item names the test to see failing first.

| # | item | test first | depends on |
|---|---|---|---|
| P1 | A conformance corpus per language (R-BLK-7): small hand-checked files with their expected outlines, run against any provider | a corpus file whose expected block the provider misses fails | none |
| P2 | Pin the rules marked `built, no test`: byte order mark (S17), sign length (S18), region depth three and overlapping region nodes (S21, S22), Python recovery size (S27), Markdown quoted headings and open fence (S35), marker inside a block (S42), blank config (S47), retirement below a depth limit (S58a), priority ties and floor, `alias` (S64, S65), unusable setting in `history` and `review` (section 7.2) | one assertion per rule that fails when the rule is removed | none |
| P3 | A linearity check per provider (R-BLK-2 rests on construction and benchmarks) | doubling a generated file more than doubles the time by a stated factor | P1 |
| P4 | Decorators, attributes and doc comments inside the span for every language that has them (R-BLK-6 is built for Python, Rust and TypeScript attributes) | a C++ `[[nodiscard]]` or Java annotation line lands inside its block | none |
| P5 | A query for the names declared or used in one block (R-BLK-13, R-BLK-14) | asking by block id returns that block's sites only | block identity |
| P6 | More languages when a use appears: PHP, Ruby, Lua, SQL, Dockerfile, diff, zsh ([rollout brief](../../sessions/treesitter-language-rollout.md)) | that language's rows in the name table | licence check per grammar |
| P7 | Record each region's language per file, not only in the provider name | a snapshot of an HTML page names `javascript` for it | snapshot format |
| P8 | Cache outlines by content id, then reparse incrementally, where a budget is missed | a benchmark row over budget | a stated budget |
| P9 | Discovery in pieces for large repositories: nearest-first, with `pending`, `partial` and `complete` states | design first | a consumer that needs it |
| P10 | Blocks named by standard paths for data formats and Markdown (JSON Pointer, heading paths; R-BLK-9) | a duplicate Markdown heading gets two names | a naming decision |
| P11 | Give the rules of this block requirement identifiers in REQUIREMENTS.md that cite them | the table cites S-numbers; no rule has two homes | acceptance |

Order: P2, then P1 and P3. The rest wait for a use.
