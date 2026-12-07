# Workflow: capturing a block

How one block goes from nothing to accepted and its legacy text removed. Each block is **one pull request** (two at most: the capture, then the removal).
The loop was shaped by the pilot ([views-and-extensions](views-and-extensions/README.md)); the lessons that changed it are in section 4.

## 1. The loop

| step | do | produce | done when |
|---|---|---|---|
| 0. **Choose** | take the next block from [BLOCK_MAP.md](BLOCK_MAP.md) section 4, or a consumer's demand; confirm the boundary there | the block's row, edited if the boundary moved (with evidence) | the row names the code it owns |
| 1. **Branch** | from a current `main`: `git fetch`; merge `origin/main` into the working branch; never discard local work to sync | a clean tree on `main`'s content | `git status` clean, `git log origin/main..HEAD` is only this block |
| 2. **Inventory** | list the code, tests, fixtures, tools and every document section that mentions the block (`grep` the names, read `cmake/modules.cmake` and the module's headers) | the source table that becomes `provenance.md` section 1 | no file in the block's code owner list is unread |
| 3. **Read the code first** | read the public headers or the module in full, then the tests; settle what is true from the code, not from prose | notes of rules, limits, errors | each limit has a number from the code |
| 4. **Reconcile** | compare each old document's claims to the code; record every disagreement | `provenance.md` section 2 (conflicts), section 3 (gaps) | every claim in the old docs is matched, a conflict or a gap |
| 4b. **Register** | note names that mislead and code that duplicates or is legacy in [BLOCK_MAP.md](BLOCK_MAP.md) sections 5 and 6, with evidence marks; do not change the code for them in this PR | new rows | each row has a where and an evidence mark |
| 5. **Write** | the six files, spec first, in this order: `spec`, `consumer`, `design`, `plan`, `provenance`, `README` | the block directory | see 3 below |
| 6. **Check the marks** | for each `built: T` open T and read its assertions; for each rule with no failing-first test, change the code (a mutation) and see a test fail, or mark it `built, no test` | marks that are true | no mark was assigned from a test title |
| 7. **Verify examples** | run every example in `consumer.md` (fixture, test or command) | examples that run | each example is a repository file or a quoted test |
| 8. **Boy scout** | fix the gaps the capture found that are small and need no decision (a missing test, a wrong sentence in an old doc, a crash on malformed input); each test seen failing first | code and test commits separate from docs where practical | open items left are decisions or large; they are in `plan.md` |
| 9. **Check links** | every relative link in the new files resolves | zero broken links | script passes |
| 10. **PR** | one PR with the block; the body lists what is captured, what was fixed on the way, the test result, and any pre-existing failure by name | the PR | CI green |
| 11. **Review** | read the whole diff as a reviewer: the code diff line by line, the spec against the code at the points a reader will rely on | findings fixed or recorded | no unmarked claim remains |
| 12. **Merge** | squash into `main` | the block on `main` | |
| 13. **Accept** | the acceptance test in [README.md](README.md): a reader without the old docs can use the block from `consumer.md`; owner confirms | state `accepted` in the map | |
| 14. **Retire legacy** | a separate PR that carries out `provenance.md` section 4: delete or replace old text, fix inbound links, move what survives | the removal PR | `grep` finds no link to a removed file; tests and link check pass |

Steps 0 to 12 are the capture; 13 and 14 happen only after the owner has used the block.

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
* **Decisions** that belong to the owner (a cap, a split, a naming) go in `plan.md` with the options, not into the code or the spec.

## 6. Keeping the map true

After each block: update its row in [BLOCK_MAP.md](BLOCK_MAP.md) (state), and the `Blocks` table in [README.md](README.md). A finding in the map that the block settles is marked settled with the block's name; a new finding is added with its evidence.
