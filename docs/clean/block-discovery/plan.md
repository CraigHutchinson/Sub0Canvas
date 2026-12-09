# Plan: block discovery

Open work only. Each item names the test to see failing first.

| # | item | test first | depends on |
|---|---|---|---|
| P1 | A conformance corpus per language (R-BLK-7): small hand-checked files with their expected outlines, run against any provider | a corpus file whose expected block the provider misses fails | none |
| P2 | Pin the rules marked `built, no test`: unusable setting in a `review` run (section 7.2) | one assertion per rule that fails when the rule is removed | none |
| P3 | A linearity check per provider (R-BLK-2 rests on construction and benchmarks) | doubling a generated file more than doubles the time by a stated factor | P1 |
| P4 | Decide whether a doc comment above a declaration is inside its block's span (R-BLK-6 says so; decorators and attributes already are, in every language; a doc comment is outside, and a file's leading comment is a `#header` fold target of its own). Moving it changes spans, signatures' lines and ids | a doc comment line lands inside its block, or R-BLK-6 is reworded | provisional (outside), DECISIONS section 9 |
| P5 | A query for the names declared or used in one block (R-BLK-13, R-BLK-14) | asking by block id returns that block's sites only | block identity |
| P6 | More languages when a use appears: PHP, Ruby, Lua, SQL, Dockerfile, diff, zsh | that language's rows in the name table | licence check per grammar |
| P7 | Record each region's language per file, not only in the provider name | a snapshot of an HTML page names `javascript` for it | snapshot format |
| P8 | Cache outlines by content id, then reparse incrementally, where a budget is missed (`RevisionIndex` cold cost on large histories is the first place to look). Set a size budget before the WebAssembly reader outlines | a benchmark row over budget | a stated budget |
| P9 | Discovery in pieces for large repositories: nearest-first, with `pending`, `partial` and `complete` states | design first | a consumer that needs it |
| P10 | Blocks named by standard paths for data formats and Markdown (JSON Pointer, heading paths; R-BLK-9) | a duplicate Markdown heading gets two names | a naming decision |
| P11 | Run a grammar's own `injections.scm` through the C query API, for a templating grammar whose host text is split across a file | such a file's guest blocks are found | a language that needs it |
| P13 | Specify the coverage report (R-BLK-16), which the spec does not cover | its rows for an unread language | none |
| P12 | Take in files whose language only the content shows when a snapshot chooses its files (spec S54) | a snapshot under a policy holds an extensionless script's blocks | none |

Order: P2, then P1 and P3. The rest wait for a use.
