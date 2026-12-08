# Follow-up session: requirement trace

Backlog: "Known issues of captured blocks". Groundwork: [tools/trace/](../../tools/trace/README.md); workflow step 7d.

## Goal
Needs correlated with rules, code and tests by generated tooling (owner, 2026-12-08), adopted one captured area at a time, and later moved into a shared
library other projects use.

## Left
* Each capture adds its table and, where it owns an id family, adds it to `covered`. Families not covered yet are most of the catalogue.
* Join rule marks and test keys to the cited files: a `built: T` rule whose test cites no need it meets, and a built need whose mapped rules have no test,
  should show.
* Citations in code: today any mention counts; decide whether a form distinguishes "implements" from "checks".
* The catalogue's `status` and `check` columns repeat what the matrix derives; decide what is generated.
* Where the shared library lives and how another project supplies its settings. That is a cross-repository change: ask the owner first.

## Done means
Every family is covered by an area, the check runs in the quick tier, and the module is consumed from its shared home.

## Environment and constraints
AGENTS.md. No dependencies; Node 20 or later.
