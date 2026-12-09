# Plan: block discovery

Open work only. Each item names the test to see failing first.

| # | item | test first | depends on |
|---|---|---|---|
| P1 | A conformance corpus per language (R-BLK-7): small hand-checked files with their expected outlines, run against any provider | a corpus file whose expected block the provider misses fails | none |
| P2 | Pin the rules marked `built, no test`: unusable setting in a `review` run (section 7.2) | one assertion per rule that fails when the rule is removed | none |
| P3 | A linearity check per provider (R-BLK-2 rests on construction and benchmarks) | doubling a generated file more than doubles the time by a stated factor | P1 |
| P4 | Put the comment lines directly above a declaration (and its attributes) inside its block's span by default (R-BLK-6; owner, 2026-12-09), then a setting for it, whether the brief line belongs to a folded one-line form, and doc comments as a canvas layer that can be shown, merged and held apart from the code | a doc comment line lands inside its block in every provider; the setting turns it off | none |
| P5 | A query for the names declared or used in one block (R-BLK-13, R-BLK-14) | asking by block id returns that block's sites only | block identity |
| P6 | More languages when a use appears: PHP, Ruby, Lua, SQL, Dockerfile, diff, zsh | that language's rows in the name table | licence check per grammar |
| P7 | Record each region's language per file, not only in the provider name | a snapshot of an HTML page names `javascript` for it | snapshot format |
| P8 | Cache outlines by content id, then reparse incrementally, where a budget is missed (`RevisionIndex` cold cost on large histories is the first place to look). Set a size budget before the WebAssembly reader outlines | a benchmark row over budget | a stated budget |
| P9 | Discovery in pieces for large repositories: nearest-first, with `pending`, `partial` and `complete` states | design first | a consumer that needs it |
| P10 | Blocks named by standard paths for data formats and Markdown (JSON Pointer, heading paths; R-BLK-9) | a duplicate Markdown heading gets two names | a naming decision |
| P11 | Run a grammar's own `injections.scm` through the C query API, for a templating grammar whose host text is split across a file | such a file's guest blocks are found | a language that needs it |
| P12 | A snapshot setting that takes in files whose language only the content shows (spec S54): off by default (owner, 2026-12-09), with room for other modes (all extensionless files, or only where the policy names the language) | with the setting on, a snapshot under a policy holds an extensionless script's blocks | none |

Order: P2, then P1 and P3. The rest wait for a use.
