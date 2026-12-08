# Requirement trace

Correlates **needs** (requirements with ids) with the **rules** that promise them and the **files** that cite them. `trace.mjs` is pure and holds no project
names, so it can move to a shared library; `settings.json` says where this project keeps things. No dependencies, Node 20 or later.

```bash
node tools/trace/cli.mjs
```

```bash
node tools/trace/cli.mjs --check
```

The first prints the matrix (`--json` for the data), the second only the faults; both exit non-zero when there is one. `test/trace.test.js` runs the check.

## What a project writes

| in | form | meaning |
|---|---|---|
| the requirements document | a table row starting with an id: `\| R-ID-1 \| the need \| ... \|` | one need; ids are never reused |
| an area's `spec.md` | rules starting `* **S1**`, `* **S1 Title.**` or `\| **S1** \|`, ending in a `[mark]` | what is promised, and how it is shown |
| the same spec | `## Requirements` with `\| requirement \| rules \| open \|`; rules as `S1, S3 to S5` | which rules meet each need; `open` names the plan item for what is not met |
| any source or test | the id, in a comment | a citation |
| `settings.json` | `covered`: id families | every need of such a family must be mapped by some area |

## Faults

A need defined twice; a mapped id that is not a need; a mapped rule the spec lacks; a mapping with neither rule nor open item; a covered need no area maps.
