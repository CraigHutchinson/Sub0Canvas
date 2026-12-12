# Workflow: capturing a block

How one block goes from nothing to accepted and its legacy text removed. Each block is **one pull request** (two at most: the capture, then the removal).
The loop was shaped by the pilot ([views-and-extensions](views-and-extensions/README.md)); the lessons that changed it are in section 4.

## 1. The loop

| step | do | produce | done when |
|---|---|---|---|
| 0. **Choose** | take the next block from [BLOCK_MAP.md](BLOCK_MAP.md) section 4, or a consumer's demand; confirm the boundary there | the block's row, edited if the boundary moved (with evidence) | the row names the code it owns |
| 1. **Branch** | from a current `main`: `git fetch`; merge `origin/main` into the working branch; never discard local work to sync | a clean tree on `main`'s content | `git status` clean, `git log origin/main..HEAD` is only this block |
| 2. **Inventory** | list the code, tests, fixtures, tools and every document section that mentions the block (`grep` the names, read `cmake/modules.cmake` and the module's headers); list every **caller** of the block's contract | the source table that becomes `provenance.md` section 1 | no file in the block's code owner list is unread, and each caller has been read where it calls |
| 3. **Read the code first** | read the public headers or the module in full, then the tests; settle what is true from the code, not from prose | notes of rules, limits, errors | each limit has a number from the code |
| 3b. **Probe** | run the block's producers on small made-up input and compare what two routes give for the same thing (two commands, two depths, two orders); a caller can break a promise the module keeps | what was run and what it showed | each promise a decision or requirement makes about outputs has been tried |
| 4. **Reconcile** | compare each old document's claims, each `DECISIONS.md` row and each `REQUIREMENTS.md` id about the block to the code; record every disagreement | `provenance.md` section 2 (conflicts), section 3 (gaps) | every claim in the old docs is matched, a conflict or a gap |
| 4b. **Register** | note names that mislead and code that duplicates or is legacy in [BLOCK_MAP.md](BLOCK_MAP.md) sections 5 and 6, with evidence marks; do not change the code for them in this PR | new rows | each row has a where and an evidence mark |
| 4c. **Settle** | where sources disagree, the same fact differs between places, or a document cuts across blocks, have an Opus review draw the line (section 1.1). **Terminology gate:** check the block's key terms against the register in [BLOCK_MAP.md](BLOCK_MAP.md) section 5 (N1-N13); a term with more than one meaning carries its qualifier at first use in the block's `README.md`, and a new ambiguity gets a register row at step 4b | one decisive line per item, in `provenance.md` section 2 | no item reads "unclear" or "both"; no unqualified multi-meaning term |
| 5. **Write** | the six files, spec first, in this order: `spec`, `consumer`, `design`, `plan`, `provenance`, `README` | the block directory | see 3 below |
| 6. **Check the marks** | for each `built: T` open T and read its assertions; for each rule with no failing-first test, change the code (a mutation) and see a test fail, or mark it `built, no test` | marks that are true | no mark was assigned from a test title |
| 7. **Verify examples** | run every example in `consumer.md` (fixture, test or command) | examples that run | each example is a repository file or a quoted test |
| 7b. **Publish the gaps** | give the block's `README.md` a **Known issues** section and register the work in [BACKLOG.md](../BACKLOG.md) (section 1.2) | known issues and backlog rows | every fault, unfixed conflict and untested rule is in both |
| 7c. **Point readers here** | the entry points name the block: the tables of [AGENTS.md](../../AGENTS.md) and [RESUME.md](../RESUME.md), the requirement rows (citing rule numbers), and the **Depends on** and **Used by** lines of the blocks beside it | no entry point sends a reader only to the old text | `grep` for the old section's links |
| 7d. **Trace the needs** | end `spec.md` with a **Requirements** table (need, rules, what is open); add a need for a promise that has none; name the ids in the tests; add the area's id family to `covered` in [tools/trace/](../../tools/trace/README.md) when it owns one | `node tools/trace/cli.mjs --check` prints nothing | every need the area meets is mapped |
| 7e. **One home, one log** | where the block's topic has a decision log or a status copy elsewhere (`DECISIONS.md` dated rows, `RESUME.md`, `BACKLOG.md`, a brief), assign the log one home and record it in the removal ledger's **log home** column; the step 14 PR reduces every other copy to a link | a log-home entry per shadow copy in `provenance.md` section 4 | no dated shadow copy is left unassigned |
| 8. **Boy scout** | fix the gaps the capture found that are small and need no decision (a missing test, a wrong sentence in an old doc, a crash on malformed input); each test seen failing first | code and test commits separate from docs where practical | open items left are decisions or large; they are in `plan.md` |
| 9. **Check the documents** | `npm test` runs `test/docs.test.js` (six tests): links and anchors, the six files, rule numbers, the plan items that Known issues cite, size budgets, index coverage, quoted titles and shingle overlap | a pass | add a check there when a capture finds a kind of error it misses |
| 10. **PR** | one PR with the block; the body lists what is captured, what was fixed on the way, the test result, and any pre-existing failure by name | the PR | the full tier and `npm test` pass locally (CI runs only the quick tier on a pull request), and CI is green |
| 11. **Review** (before step 12, by a reviewer that did not write the block; an Opus agent will do) | the code diff line by line, the spec against the code, each `built: T` mark against T's assertions, and what Known issues misses | findings fixed or recorded | no unmarked claim remains |
| 12. **Merge** | squash into `main` | the block on `main` | |
| 13. **Accept** | the acceptance test in [README.md](README.md): a reader without the old docs can use the block from `consumer.md`; owner confirms. The report that closes a capture gives the owner what to accept: the known issues, the decisions waiting, what removal would delete, and the standing ledger's total lines | state `accepted` in the map | |
| 14. **Retire legacy** | a separate PR that carries out `provenance.md` section 4: delete or replace old text, fix inbound links, move what survives, reduce log copies to links (step 7e). **Time-box:** a ledger row not carried out within the next two captures after acceptance becomes a [BACKLOG.md](../BACKLOG.md) item automatically, with its line count and its gating event; a row whose gating event has happened is stale and is corrected in the change that notices it | the removal PR, or the backlog item | `grep` finds no link to a removed file; tests and link check pass; no standing row is older than two captures without a backlog item |

Steps 0 to 12 are the capture; 13 and 14 happen only after the owner has used the block.

### 1.1 The Opus review

Ask an agent running Opus, read-only, when a capture meets any of:

* two sources, or a source and the code, that disagree on more than a plain mistake;
* one rule, name or number stated differently in more than one place, and a single home to choose;
* text that cuts across blocks: which block owns it, and what the others link.

Give it the items, the evidence (file and line) and the choices. It answers with **one line per item**: what is true or which place is the home, and why.
An item that is the owner's to decide stays one: the line names the options and the one it recommends, and the item goes to `plan.md`. Its answer is checked
against the code before it is written down.

### 1.2 Known issues and the backlog

A reader of a block must meet its gaps without reading the plan. `README.md` has a **Known issues** section: one line per issue, saying what goes wrong for a
user of the block, with the plan item that resolves it. [BACKLOG.md](../BACKLOG.md) "Known issues of captured blocks" holds one task per issue or per group
that is one piece of work, and says whether it needs the owner. The plan item holds the detail and the test; the other two link to it. A fixed issue leaves
all three.

### 1.3 Areas that are not C++

For the viewer, a tool or a format, the contract is what a user or another program can rely on: exported functions, file and message shapes, URL
parameters, keys and what appears on the page. Step 3 reads those, step 3b drives the page or the command, and step 7 runs each example there. A rule with
no automated test says how it was checked.

## 2. Roles of the files (reminder)

`spec` promises, `consumer` instructs, `design` explains, `plan` lists what is left, `provenance` accounts for the old sources. A fact lives in one; the others link.

## 3. Writing rules (as practised)

* **Rules are numbered** (`S1`...) so a test, a review comment or a commit can cite one. A new rule takes the next number; a removed rule's number is never reused.
* **Marks are one of three:** `built: <tests>`, `built, no test` (the code enforces it and no test seen fails without it), `planned`.
* **No time words** ("now", "previously", "newly", "recently"). Dates appear only in provenance and the map's evidence line.
* **Limits are numbers.** If the code has a limit, the spec states it; "bounded" without a figure is not a rule.
* **Not-provided is stated.** A consumer must be told what the block does not do and where to go instead.
* **Decisions carry the rejected alternative and the reason**, in `design.md`, with the open ones marked and their settling evidence named.
* **Size.** A block that cannot be read in one sitting is too big: split it in the map first.
* **Line length.** Prose lines are wrapped at about 160 characters, as in [AGENTS.md](../../AGENTS.md) (tables and code blocks exempt); in `spec.md`, one claim per bullet. A paragraph-length line is a review cost, not compaction.
* **The removal ledger is quantitative.** Each row of `provenance.md` section 4 states the old text, its line count, when it may go, what replaces it, and its log home (step 7e). The corpus's true size is living plus clean minus ledgered, and the ledger is how that stays a number (step 14's time-box).
* **Size budget.** Size is a number: `spec.md` is 200 lines or fewer and `consumer.md` 120 lines or fewer. A file over its budget is split in the block map before capture: the split is settled at step 0, not found during the capture. The capture PR (step 10) states the block's total lines and the total lines of its removal ledger (`provenance.md` section 4), so the compaction the block makes is a number in the PR. `test/docs.test.js` checks the two budgets.

## 4. Lessons from the pilot

| lesson | change to the loop |
|---|---|
| Test attributions made from titles were wrong in several places | step 6: open each test and read its assertions |
| Fourteen rules had no test; most passed on first run, so passing proved nothing | step 6 and 8: mutate the code; a test never seen failing is not evidence |
| A guard added for malformed input broke an existing exact-count test | step 8: run the whole suite after each fix, not the new test alone |
| Examples with invented identifiers (link kinds, fields) did not match the fixture | step 7: copy from the fixture; do not paraphrase |
| The old document was wrong in three places the code made plain | step 4: expect the old docs to be behind the code; the code wins |
| A hard reset to sync the branch was refused by the harness, and rightly: it could have destroyed work | step 1: sync by merge; nothing is discarded to make a branch tidy |
| The first draft of one rule said "never fails" while the code could throw | step 11: read every absolute word ("never", "always", "exactly") against the code |

## 5. Conventions

* **Branch:** the session's working branch; one block per PR; the PR is squash-merged, so history on `main` is one commit per block.
* **Commit message:** an imperative first line; a body saying what the code or test now does and what was checked; the session's attribution trailers.
* **PR body:** what, why, tests (counts, and every failing test named with whether it was already failing), no promises about later work.
* **Pre-existing failures** are named in the PR, never hidden and never "fixed" by loosening a check. Skipped tests (a missing native build) are stated with their count.
* **Never** delete old docs in the capture PR; never reorganise code modules in a docs PR; never change a public contract to make the spec simpler (record it as a decision instead).
* **Decisions** that belong to the owner (a cap, a split, a naming) go in `plan.md` with the options, not into the code or the spec; one that cannot wait is taken provisionally and recorded in
  [DECISIONS.md](../DECISIONS.md) section 9, as [AGENTS.md](../../AGENTS.md) says.

## 6. Keeping the map true

After each block: update its row in [BLOCK_MAP.md](BLOCK_MAP.md), the one place a block's state is written, and add it to the `Blocks` table in [README.md](README.md). A finding in the map that the block settles is marked settled with the block's name; a new finding is added with its evidence.

## 7. After capture

A captured block is true only while changes keep it so. A change to code or a contract a block owns updates that block in the same change: the rule and its
mark in `spec.md`, the example in `consumer.md` if it moved, and **Known issues**, `plan.md` and the backlog row when something is fixed or found. The
reviewer of any pull request that touches an owned file checks this.
