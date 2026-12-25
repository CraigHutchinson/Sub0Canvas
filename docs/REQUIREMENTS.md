# Requirements: what consumers rely on, independent of how it is built

Status: living (2026-11-18). The catalogue the tests check. Use cases are in [USE_CASES.md](USE_CASES.md), the design that answers them in
[BACKBONE.md](BACKBONE.md) and [block discovery](clean/block-discovery/README.md), the testing method in [TESTING.md](TESTING.md).

## How to read and change this

* A requirement is **behaviour a consumer can observe**, stated without naming a type, a container or an algorithm. "A rename keeps the block's
  identity" is a requirement; "`BlockIndex` matches by token Jaccard >= 0.5" is a design choice that serves it, and may change.
* Each has an id that is never reused, the use cases it serves (U1-U12), a status (**built**: checked and true today; **design**: a target, with the
  slice that will build it) and its **check**: the test that fails when it stops being true. A test names the ids it checks in a comment.
* Tests of built requirements go through a **driver** where the architecture is expected to move (`lib/tests/doc_driver.hpp`): identities are
  compared, never parsed; blocks are found by name; history uses the format's carry names. When B1 puts a store in the path, the driver changes and
  the requirement tests do not.
* **R-REN** requirements are renderings a model reads. Their exact wording is the requirement, because a change of wording changes what the model
  does and is measured in Sub0Squad (TESTING.md, L4). They are pinned exactly on purpose; change them with an A/B, not to make a test pass.
* Changing a requirement is a design change: edit it here in the same commit as the test, and say why in the commit.

## U1: an agent's working document (built)

### The canvas (R-CAN)

| id | requirement | status | check |
|---|---|---|---|
| R-CAN-1 | A transaction applies entirely or not at all; a refused one changes nothing and keeps the revision. | built | `test_edits` (canvas), `test_canvas_model` |
| R-CAN-2 | Operations are numbered against the revision the author saw; several apply together; insertions after one line keep the order given. | built | `test_edits`, `test_views`, `test_canvas_model` |
| R-CAN-3 | Overlapping operations in one transaction are refused, saying so. | built | `test_edits`, `test_canvas_model` |
| R-CAN-4 | A stale transaction is rebased through later edits when it does not touch what they changed (every line it wrote lands, in order); otherwise it is refused naming the conflicting author and revision. | built | `test_edits`, `test_canvas_model` |
| R-CAN-5 | History is never rewritten: a revert is a new revision; every revision stays readable. | built | `test_edits`, `test_canvas_model` |
| R-CAN-6 | A function is replaced by name, down to a one-line function; a member sent from column 0 keeps its indentation; a name not yet present is added at the end of the file. | built | `test_edits`, `test_views` |
| R-CAN-7 | A whole-text replacement is a new revision; a path not yet on the canvas is added at revision 1. | built | `test_views` |
| R-CAN-8 | The log says who changed which span of which file into which revision, and each file's current revision. | built | `test_views` (`logJson`); format detail in Sub0Squad's portal |

### Edit replies (R-EDIT)

| id | requirement | status | check |
|---|---|---|---|
| R-EDIT-1 | Every reply form (`LINES`, `AFTER`, `SYMBOL`, `FILE`, `READ`, search/replace) means the same transaction as the operation it names. | built | `test_canvas_model` (LINES, AFTER via the reply text), `test_edits` |
| R-EDIT-2 | A SEARCH must match exactly once; otherwise the reply is refused naming the edit ("does not appear", "more than once"); other files are untouched. | built | `test_edits` |
| R-EDIT-3 | Line edits name lines of the draft shown; out of range is refused naming the file's length; one kind of edit per file per reply. | built | `test_edits` |
| R-EDIT-4 | Tolerance for what models really write: a copied number column, markers inside a LINES edit, indented markers, a merge conflict inside a SEARCH, a first line that lost its start, and indentation re-based to the file's. | built | `test_edits` |
| R-EDIT-5 | A path outside the allowed set is refused. | built | `test_edits` |
| R-EDIT-6 | Malformed replies (unclosed block, no edit block, an empty block) are refused naming what is wrong; a header written twice is read once. | built | `test_edits` |
| R-EDIT-7 | Every recorded reply shape seen on real runs gives its intended result, and the classic applier agrees where it applies; a refused reply leaves the canvas exactly as it was. | built | `test_replies` over `fixtures/replies` (30 cases, moved from Sub0Squad 2026-11-18 with `applyReply`) |
| R-EDIT-8 | A reply may be applied partially: every operation that can apply does, each against the revision the author was shown, and each part that cannot is named; a reply that failed to parse is refused whole. | built | `test_replies` |

### Turn control (R-TURN)

| id | requirement | status | check |
|---|---|---|---|
| R-TURN-1 | A reply cut off by the output limit and its continuation join into the reply that was meant: at a line boundary, with the overlap the model repeated removed once. A block begun again replaces the cut one, the complete blocks before it stand, and no header is read as text. | built | `test_turn_control` |
| R-TURN-2 | The continuation request quotes where the reply stopped and asks for the text that follows (mid-line or from the next line); a reply cut inside an edit block is recognised, so it is continued by appending. | built | `test_turn_control` |
| R-TURN-3 | A whole file cut off by the limit is completed from the previous revision (back to its last complete definition, then the previous functions after it), so no code on either side is lost. | built | `test_turn_control` |
| R-TURN-4 | A runaway reply is detected while it streams (a long SEARCH, a repeated cycle, a run of comments, a restated draft or echoed view), and a normal reply is left alone. | built | `test_turn_control` |
| R-TURN-5 | An edit overrun is detected: a SEARCH covering most of an existing file (a rewrite in disguise) or one edit past the size limit; a stub or new file is not judged. | built | `test_turn_control` |
| R-TURN-6 | A runaway that is a loop says what repeated (`Runaway::detail`, for example the same lines some times over), so a caller can write a message of its own; other runaways leave it empty. | built | `test_turn_control` |
| R-TURN-7 | A C-like source file cut off part way through a block is recognised (`endsInsideBlock`; never Python): braces still open at its end, ignoring braces in strings, characters and comments and counting an unfinished last line; a closed file and empty text are not. | built | `test_turn_control` |

### Views and reads (R-VIEW)

| id | requirement | status | check |
|---|---|---|---|
| R-VIEW-1 | A file that fits its budget is shown whole; otherwise function bodies fold to one line naming the folded range, and structure (includes, classes, namespaces, signatures) stays. | built | `test_edits` (folded views) |
| R-VIEW-2 | Lines named by a failure keep their region open while the budget allows; bodies of one or two lines are never folded. | built | `test_edits` |
| R-VIEW-3 | By default only functions worth folding are regions. | built | `test_views` |
| R-VIEW-4 | Addressing by name reaches every function, down to one line. | built | `test_views` |
| R-VIEW-5 | A section view opens the owner's function and folds its neighbours, naming each fold. | built | `test_views` |
| R-VIEW-6 | A read names lines or a symbol and gets numbered lines; a read of a path alone gets the outline, never the whole file; a read of what does not exist gets a short message. | built | `test_edits`, `test_views` |
| R-VIEW-7 | The language of a file is chosen from its path. | built | `test_views`. Detection from file name, extension and `#!` is R-BLK-8 (`Languages::detect`, `test_blocks`). |

### Skeletons (R-SKEL)

| id | requirement | status | check |
|---|---|---|---|
| R-SKEL-1 | `@@ signature` lines become functions whose bodies raise "not implemented: name", in Python, C++ and JavaScript; each is addressable by name. | built | `test_views` |
| R-SKEL-2 | C++ stubs compile cleanly under strict warnings: `<stdexcept>` added, named parameters used, prototypes for file-scope functions (none for methods). | built | `test_views` |
| R-SKEL-3 | A line that is not a signature, or a function declared twice, is refused with its line; a file with no `@@` is unchanged. | built | `test_views` |

### Block identity (R-ID)

The promise, rule by rule, is the [block identity spec](clean/block-identity/spec.md): sections 2 and 3.

| id | requirement | status | check |
|---|---|---|---|
| R-ID-1 | Every function-like block has an identity; a line resolves to the innermost block holding it; text outside every block resolves to none. | built | `test_doc_layers` |
| R-ID-2 | A SYMBOL replace keeps the identity; a block that moved keeps its own and resolves to its new lines. | built | `test_doc_layers` |
| R-ID-3 | A block's history records each change of its text with the turn it happened in; an untouched block records nothing. | built | `test_doc_layers` |
| R-ID-4 | A whole-file rewrite that reorders, re-signs and renames keeps every identity and says how (`resigned`, `renamed`). | built | `test_doc_layers` |
| R-ID-5 | A split keeps the original's identity; the new part gets its own. | built | `test_doc_layers` |
| R-ID-6 | A merge sends the merged identity to the survivor, and the survivor's history includes the merged block's. | built | `test_doc_layers` |
| R-ID-7 | A deleted block's items are orphans, and every rendering says the function no longer exists. | built | `test_doc_layers` |
| R-ID-8 | A block written again gets its identity back (`revived`). | built | `test_doc_layers` |
| R-ID-9 | A block moved to another file keeps its identity there (when the old file is updated first: [spec](clean/block-identity/spec.md) S14). | built | `test_doc_layers` |
| R-ID-10 | Indentation-based languages get identities by the same rules. | built (Python) | `test_doc_layers` |
| R-ID-11 | Identities are opaque: consumers compare them and never derive meaning from their spelling. | built (as a test rule) | the driver; `test_attempt_replay` maps ids one to one rather than comparing spellings |
| R-ID-12 | Two replays of a repository's history give a block the same id when both see it appear, or both start after it. | partly: not when one starts before the block appears and the other after | `test/snapshot.test.js`; [block identity](clean/block-identity/spec.md) S50 |
| R-ID-13 | A new block does not take the id, and so the items, of an unrelated block deleted from another file. | built | `test_block_index` |
| R-ID-14 | A change says which lines of each block it touched. | built | `test_hunks` |

### Layer items (R-ITEM; the L rules are in the [layer item spec](clean/layer-item/spec.md))

| id | requirement | status | check |
|---|---|---|---|
| R-ITEM-1 | An item's number is its place in the whole layer, and leaving other items out does not change it. | built | `test_store` |

### Extensions and views (R-EXT, U7; the S rules are in the [views spec](clean/views-and-extensions/spec.md))

| id | requirement | status | check |
|---|---|---|---|
| R-EXT-1 | A consumer adds pages, panels and views to the viewer as data only: nothing it supplies is run. | built | `test/view-shell.test.js` |
| R-EXT-2 | An invalid declaration is refused whole, and what was shown before stays. | built | `test/view-shell.test.js`, `test/view-contract.test.js` |
| R-EXT-3 | A view shows a bounded part of a layer and says what it left out. | built | `test/view-shell.test.js`, `test/view-contract.test.js` |
| R-EXT-4 | A view whose renderer is not there still shows its items. | built | `test/view-shell.test.js` |
| R-EXT-5 | A drawn graph does not move when only text, state or live marks change. | built | `test/view-shell.test.js` |
| R-EXT-6 | A source's contributions change only with a whole cut, and a pinned view keeps them. | built | `test/view-shell.test.js` |
| R-EXT-7 | A graph draws what it can of a faulty structure and says what it could not. | built | `test/view-contract.test.js` |

### The viewer's sources (R-SEAM, U7; the S rules are in the [provider seam spec](clean/provider-seam/spec.md))

| id | requirement | status | check |
|---|---|---|---|
| R-SEAM-1 | What a source publishes reaches the page only as whole cuts: a failed or partial read changes nothing shown. | built | `test/provider.test.js` |
| R-SEAM-2 | A file that changes while it is read is never shown as a mixture of versions. | built | `test/provider.test.js` |
| R-SEAM-3 | Growing text is shown once and in order, and what was dropped is marked. | built | `test/provider.test.js` |
| R-SEAM-4 | What a reader may no longer see is withdrawn from the page, or, for source already shown, marked as no longer readable. | built; removing shown source at once as a choice is open (provider seam plan P1) | `test/provider.test.js`, `test/view-shell.test.js` |
| R-SEAM-5 | A change asked from the page is made only after the reader confirms it, and at most once. | built | `test/commands.test.js` |

### The issues layer (R-ISS)

| id | requirement | status | check |
|---|---|---|---|
| R-ISS-1 | A failing test lands on its suspect block (named like the test, or holding the literal under test, rarer tokens weighing more), marked suspect. | built | `test_doc_layers`, `test_attempt_replay` |
| R-ISS-2 | A literal held by several blocks points at none of them: no pointer is better than a wrong one. | built | `test_doc_layers` |
| R-ISS-3 | A diagnostic lands exactly on the block holding its line; one message at several places is one item with an anchor per place; the first occurrence keeps its context. | built | `test_doc_layers`, `test_consumer_contract` (`g8`) |
| R-ISS-4 | A diagnostic outside every block keeps its path and line. | built | `test_doc_layers` |
| R-ISS-5 | An item's key is the same across turns whatever its number. | built | `test_doc_layers`, `test_attempt_replay` |
| R-ISS-6 | Python's syntax check, naming a line, lands like a diagnostic. | built | `test_doc_layers` |
| R-ISS-7 | A runner that reports no expression is localised from the test's own function in the test sources given; without them, no anchor. | built | `test_doc_layers` |
| R-ISS-8 | Carriage returns from a Windows runner, even inside a line, change nothing. | built | `test_doc_layers` |

### Renderings a model reads (R-REN: exact wording pinned on purpose)

| id | requirement | status | check |
|---|---|---|---|
| R-REN-1 | The summary: a count line naming the read keyword, then one line per item with its title and where it is ("likely in term() (lines 16-24)", "in 3 places: ..."). | built | `test_doc_layers` |
| R-REN-2 | An item in full: the producer's text, then its block's CURRENT numbered lines, or that it no longer exists, or its loose line. | built | `test_doc_layers` |
| R-REN-3 | The first few items in full within a character budget (the first always), a function shown once then named, the rest left to a read. | built | `test_doc_layers` |
| R-REN-4 | Focus lines for every item that resolves to a block, so folded views keep them open. | built | `test_doc_layers` |
| R-REN-5 | `READ: ISSUE n` (and `ISSUES a, b`) is read in order; a path containing "ISSUE" is not. | built | `test_doc_layers` |

### The interchange format (R-FMT)

| id | requirement | status | check |
|---|---|---|---|
| R-FMT-1 | A snapshot is valid JSON with the schema name, the turn, each file's text and revision, the blocks, their history and every layer's items and anchors. | built | `test_doc_layers`, `test/mock.test.js` |
| R-FMT-2 | Within `layered-doc-1` the format grows additively: a reader ignores fields it does not know. Older shapes are not read. | built (as a rule) | `test/model.test.js` (validation), `check_one_account` (committed fixtures) |
| R-FMT-3 | A snapshot writes each item's `id`, each anchor's `column` and range where known, a `layerMeta` entry for the issues, each file's `revisionId` and `textId`, and the `policies` that made it. | built | `test_doc_layers`, `test/mock.test.js` |
| R-FMT-4 | A snapshot's `events` are those since the previous one, `eventsFrom` says where they start in the log, and concatenating the turns gives the block events in order. | built | `test_doc_layers`, `test/mock.test.js` |
| R-FMT-5 | Texts can travel by content id: a text is carried once per document, a snapshot alone carries what it needs, and the viewer resolves them from any turn of the document; 8 turns cost a few times one. | built | `test_doc_layers`, `test/mock.test.js` (g7: 2.5x) |

### The use case end to end (R-U1)

| id | requirement | status | check |
|---|---|---|---|
| R-U1-1 | Replaying a persisted attempt gives the same blocks per file (names and lines) as the attempt recorded. | built | `test_attempt_replay` over `fixtures/mock` |
| R-U1-2 | Identities correspond one to one with the recorded ones across every turn of the attempt. | built | `test_attempt_replay` |
| R-U1-3 | Each turn's identity history matches (carry and block). | built | `test_attempt_replay` |
| R-U1-4 | The same verdict gives the same issues: keys in order, kinds, anchors on the same blocks with the same confidence, a diagnostic at several places and its notes included. | built | `test_attempt_replay` (test failures, compile errors, `g8`'s message at three places with notes) |

### The viewer (R-VWR, U7)

| id | requirement | status | check |
|---|---|---|---|
| R-VWR-1 | Folders of attempts, or loose turn files, load as documents; a malformed file is reported, not fatal. | built | `test/model.test.js`, `test/mock.test.js` |
| R-VWR-2 | Layers are whatever the files hold; every revision of every file is available. | built | `test/model.test.js` |
| R-VWR-3 | A block's identity history across turns: kept, renamed, re-signed, merged, retired, revived; orphans listed and reattached on revival. | built | `test/model.test.js` |
| R-VWR-4 | Code to layers and back: everything attached to a block, and one item fanned out to all its anchors in stepping order. | built | `test/model.test.js` |
| R-VWR-5 | An item is traced across turns by its id, not its title. | built | `test/model.test.js` |
| R-VWR-6 | Events are read in `eventsFrom` order; a gap or an overlap is reported. | built | `test/mock.test.js` |
| R-VWR-7 | A persisted attempt validates, every item has a stable id, and every block anchor resolves to a live block. | built | `test/mock.test.js` |

## Sub0Squad's use, mapped (the coverage audit of 2026-11-18)

Every library call Sub0Squad makes (`grep` over its `src/`), the requirement it relies on, and where that is checked. A row whose check is only in
Sub0Squad is a gap here.

| Sub0Squad use | relies on | checked here |
|---|---|---|
| `canvas_agent.cpp`: the layered verdict (`parseIssues` with test sources, `layerSummary`, `layerInline`, `layerFocus`, `layeredJson` per turn) | R-ISS-1..8, R-REN-1..4, R-FMT-1, R-U1 | yes |
| `canvas_agent.cpp`: READ ISSUE answered by `layerDetail` | R-REN-2, R-REN-5 | yes |
| `canvas_agent.cpp`, `llm_agent.cpp`: reads (`parseReadRequests`, `answerRead`) | R-VIEW-6 | yes |
| `canvas_agent.cpp`, `blocks.cpp`, `fork.cpp`: `parseCanvasReply`, `applyEdits`, `replaceText`, `revertTo`, `textAt`, `logJson` | R-EDIT-1..6, R-CAN-1..8 | yes |
| `canvas_agent.cpp` (`applyCanvasReply`, now `applyReply` here): a parsed reply applied all or nothing across files | R-EDIT-7, R-EDIT-8, R-CAN-1 | yes (moved here 2026-11-18; a Sub0Squad PR adopts it) |
| `canvas_agent.cpp`, `llm_agent.cpp`: `joinContinuation`, `continuationText`, `continuationPrompt`, `detectRunaway`, `detectEditOverrun` (turn control, moved here) | R-TURN-1..7 | yes (moved here 2026-11-18; a Sub0Squad PR adopts it) |
| `fork.cpp`, `contract.cpp`, `test_mends`: `expandSkeleton`, `sectionView`, `foldRegions(…, all)` | R-SKEL-1..3, R-VIEW-4, R-VIEW-5 | yes (moved here from Sub0Squad's `test_blocks`) |
| `agent_card.cpp`, `fork.cpp`: `foldedView` | R-VIEW-1, R-VIEW-2 | yes |
| the language of a file (`Languages::detect`) | R-VIEW-7, R-BLK-8 | yes |
| the adaptive threshold, clipping, the `SUB0SQUAD_ISSUE_*` switches | squad policy, not library behaviour | stays in Sub0Squad |

## The consumer contract (R-CONS; MOCK_SQUAD.md section 3)

What a consumer such as Sub0Squad relies on, proved by the mock squad (`consumer/mock_squad/`), a separate project that fetches this library through CPM and
links only its public target.

| id | requirement | status | check |
|---|---|---|---|
| R-CONS-1 | The library builds as a CPM dependency with public headers alone, under the consumer's own `-Werror`, and says the release it is: the same version in `CMakeLists.txt` and `package.json`, never older than the newest tag. | built | `test_consumer_mock_squad` (`ctest --build-and-test`), check (a) and (f) of `test_consumer_contract` |
| R-CONS-2 | Whole attempts as the squad lives them (a one-shot fix, reads, a rename, a re-signing and a move over turns, a cut-off continuation, a loop rolled back, two actors, a FILE beside a bad EDIT, malformed blocks, a worse revision undone) end as the scenario's hand-written outcome sequence, final files, refusal texts and identity expectations say. | built | `test_consumer_contract` over `fixtures/scenarios/squad` |
| R-CONS-3 | A refused reply leaves every file and revision as it was, checked on the canvas itself; every block anchor of a turn file resolves to a live block; a scenario run twice gives the same bytes, equal to the stored attempt in `fixtures/mock`. | built | `test_consumer_contract`, checks (d) and (e) |
| R-CONS-5 | With `useStore` the loop's verdicts go through a store and equal the direct ones byte for byte (every scenario is re-run with the policy flipped); the persisted store events replay, and a checkpoint plus the tail restores, to the live snapshot; B15 (a flapping test: open, done, reopened, one key) and G4 (one item through a rename, a re-signing and a move) give hand-written event counts and states per verdict. | built (MS3) | `test_consumer_contract`, `expect-store` |
| R-CONS-6 | Two actors on one block (MS4): a claim, or an edit that changes a block another actor holds, is refused naming the holder and the expiry (`held (write) by mock/a until 1300`) and leaves every file and revision as it was; the same edit and the same claim succeed at `at + ttl` (exclusive, no `expire` event needed); an edit to another block lands; the expire step writes the lapse down. | built (MS4) | `test_consumer_contract`, `expect-claims`; scenarios `b14-claim-contention`, `b14-claim-expiry` |
| R-CONS-7 | Claims settle the same on every replica (MS4): two takes made offline, each lamport 1, are ordered by `(lamport, writer)`, the later kept as refused naming the earlier, and the persisted claim files are byte-identical when the replicas merge in the other order; a claim on a block that was merged into another covers the survivor, a stale writer naming the merged block by its old id is refused naming the holder, and after the release its claim on that id is taken and covers the survivor; the persisted claim events replay to the live claims. | built (MS4) | `test_consumer_contract`, `expect-claims` and the merge-order re-run; scenarios `b14-claim-merge-order`, `b8-claim-follows-merge` |
| R-CONS-8 | Pinned workers through a session (MS5): two workers pinned at one revision land their edits through `stage` then `land`; a disjoint edit lands rebased over the other's (its lines shifted, the revision log naming each author as `mock/<actor>`); an overlapping one is refused naming the other actor and the revision, and its hunk stays with the view; `since` returns a brief that names the overlap and changes nothing (canvas, session log, pending work); `advance` refuses the kept hunk again (`refused 1`), moves the pin to the tip and keeps the hunk for a redo, which then lands from the new text; the persisted session events replay to the same views. | built (MS5) | `test_consumer_contract` (outcome needles, final file, the loop's own invariants); scenario `b8-pinned-workers-land` |
| R-CONS-9 | A tip worker beside a pinned one (MS5): a worker that follows the tip refreshes in `brief`, `elided`, `compacted` and `full`; at one position the four forms agree on the position they stand for, the files and the events they hold, each carries a brief of at most 520 bytes, and the delta behind each, applied to the view's old state (net regions, and the edit steps replayed in order), gives the canvas's text; after an acknowledged refresh a further one holds no file. | built (MS5) | `test_consumer_contract` (`checkViews`, with a negative check) and the loop's per-refresh R-PIN-6 check; scenario `b14-tip-worker-four-forms` |
| R-CONS-4 | Every row of "Sub0Squad's use, mapped" is exercised by a scenario or deferred in writing with its reason; a new row fails the test until it is mapped. | built | `test_consumer_contract`, check (b) |

## U2-U12: requirements the groundwork must meet (design)

Stated now so that B0-B4, G1-G5, S0-S4, D0-D3, E1 and C1 are built to them, and so that nothing built for U1 forecloses them. Each becomes a test when
its slice is built.

### Block discovery (R-BLK; the S rules are in the [block discovery spec](clean/block-discovery/spec.md))

| id | requirement | serves | slice | status | check |
|---|---|---|---|---|---|
| R-BLK-1 | Discovery is deterministic and total: any text, never a throw; syntax errors give a partial outline, marked so. | all | D0 | built | S1, S2, S7: `test_blocks`, `test_treesitter` |
| R-BLK-2 | Linear in the size of the file. | U4 | D0, S0 | by construction (one pass per provider) | `Sub0Canvas_Bench` rows; no per-provider linearity test (block discovery plan P3) |
| R-BLK-3 | Nodes nest: a child within its parent, siblings disjoint, spans within the file. | all | D0 | built | S3, S39: `test_blocks` |
| R-BLK-4 | A node that carries an identity has a non-empty name; one that cannot be named never carries an identity. | U1, U3 | D0 | built: no built-in provider makes a nameless block | S4: `test_treesitter` |
| R-BLK-5 | A brace, keyword or marker inside a string or comment never opens or closes a block. | all | D0 | built; a damaged Python file may read a declaration inside a later string | S5, S40: `test_blocks`, `test_treesitter` |
| R-BLK-6 | Decorators, attributes and doc comments are inside their block's span. | U1, U5 | D0 | built, with no setting yet to turn it off | S26, S73: `test_treesitter` (R-BLK-6 cases); the setting is block discovery plan P4 |
| R-BLK-7 | Each supported language has a hand-checked conformance corpus, and a provider replaces another for a language only when it scores at least as well. | all | D1 | open | block discovery plan P1 |
| R-BLK-8 | The language is detected from the content, with the file name, extension and `#!` line as the hint: C++ in a `.c` file is read as C++, and a region of one language inside a file of another is read as its own. | all | D0 | built | S11 to S24: `test_blocks` |
| R-BLK-9 | Data formats and documents have blocks named by their standard paths (JSON Pointer, element paths, heading paths). | U3, U9 | D2 | partly: Markdown headings are named by their text, data nodes by path under a policy | S48: `test_blocks`; standard paths are block discovery plan P10 |
| R-BLK-10 | A change of provider for a language keeps identities by the usual rules and reports, never silently retires, blocks the new provider does not see. | U3, U4 | D0, D3 | covered for live reindexing | `test_block_index` checks carried, added, held and restored identities; `test_doc_layers` checks provider versions in snapshots |
| R-BLK-11 | Structure is derived: the same text, language and provider give the same outline and the same identities, whatever view or caller asks. | all | D0 | built | S1, S6: `test_treesitter` |
| R-BLK-12 | Folding is the caller's: a view chooses what is open, to what depth, within what budget; no view request changes the document, its identities or its history. Identity granularity is a per-document policy, recorded in the snapshot, changed only as a reported migration. | U1, U5, U7 | D0 | built | S43 to S59: `test_blocks`, `test_block_index`, `test_git_source`, `test_revision_index`, `test/snapshot.test.js` |
| R-BLK-13 | For any block, file or scope, the declared functions and types are listed with their scoped names, signatures and doc summaries, without their bodies. | U1, U2 | after the one engine | built for a file and a scope; no query for one block | S60: `test_treesitter`, `test/names-cli.test.js`; plan P5 |
| R-BLK-14 | Whether a use of name X (a call, another reference, a type mention, an import or alias) occurs in a block, file or scope can be asked, answering with each site, its kind and its enclosing block or file. It errs towards reporting: it never says which definition is meant, and says when part of what was searched could not be read reliably. | U2, U3, U12 | after the one engine | built; a block is asked about by its enclosing name on each site | S61 to S63: `test_treesitter`, `test/names-cli.test.js`; plan P5 |
| R-BLK-15 | Each outline says whether a grammar (`tree`), a hand-written reader (`legacy`) or nothing (`none`) read it, apart from `partial` and from an empty outline. | all | D3 | built | S8: `test_blocks` |
| R-BLK-16 | A gap report gives deterministic file counts per language and support level for a scope: in a snapshot, a query, the command line and the viewers. | all | D3 | built | `test_query` (R-BLK-16 case), `test/coverage-cli.test.js`, `test/model.test.js` |
| R-BLK-17 | A qualified name is written the way its language writes it, and its address splits it into the same scopes. | all | D0 | built | S10: `test_folding` (conformance table) |

### Folding (R-FOLD; FOLDING.md)

Folding is a core feature (owner, 2026-12-02). Slices F0-F8 are FOLDING.md section 9; the defects F0 fixes are recorded in [sessions/folding/regionview-review.md](sessions/folding/regionview-review.md).

| id | requirement | serves | slice | status | check |
|---|---|---|---|---|---|
| R-FOLD-1 | A fold, an expansion, a change of detail level or a budget is a parameter of one view: it writes nothing to the document, its identities, its history or the store (R-BLK-12 for every level and preset). | all | F3 | built | `test_doc_layers` `fold-never-moves-a-block` |
| R-FOLD-2 | Every caller (views, claims, the block index) finds the same marker regions for the same text and language: the same set, names, spans and nesting, by one rule of nesting. | U1, U5 | F0 | built | `test_claims` `region-set-same-for-every-caller`, `region-nesting-dotted-agrees-with-position` |
| R-FOLD-3 | Region markers are read in the language's comment forms (`//`, `#`, `--`, `<!-- -->`, `/* */`, `#region`, `#pragma region`), with or without a space before `#region`; a marker inside a string or a block comment is not a marker. A marker's name is its first word; the rest is description and annotation fields. | all | F0 | built | `test_blocks` `region-markers-per-comment-style`, `region-marker-in-comment-or-string-ignored`, `region-name-first-word-rest-description` |
| R-FOLD-4 | An unnamed, unclosed, stray, mismatched (`#endregion other`) or duplicate-named marker is reported (the outline is partial, naming the line) and never re-pairs other markers; no block is dropped from the outline because a marker cuts it; a view reports a partial outline. | all | F0 | built | `test_blocks` `region-unnamed-marker-keeps-pairing`, `region-endregion-name-mismatch-partial`, `region-duplicate-name-reported`; `test_folding` `region-view-reports-partial` |
| R-FOLD-5 | Any outline node or line range can be a fold target: a marker region, namespace, class, struct, enum, function, an access section, a boilerplate range (licence header, includes, imports), a volatile region. | U1, U5, U7 | F2 | built for source targets emitted by the current providers; and volatile regions (`virtual_blocks.hpp`) | `test_folding` checks container targets, including CMake control blocks outside the identity index |
| R-FOLD-6 | A target is shown at one of an ordered set of detail levels (line, names, signatures, declarations, full); each shows everything the one below shows; line numbers are the file's at every level. | U1, U5, U7 | F3 | built | `test_folding` checks that numbered source lines are cumulative across all five levels |
| R-FOLD-7 | A target is addressed by its qualified name (region path, `Class::member`, region-qualified function) or a line range; an ambiguous name is refused naming the candidates. | U1 | F0 | built for structured views and reads | `test_folding` checks qualified reads and addressable ambiguity candidates |
| R-FOLD-8 | An agent can expand any target, and raise its detail level, with one request each; a read of a region by name answers its lines; a request for a target not in the view gets a short message. | U1 | F0, F3 | built for scoped requests and exact-span reads | `test_folding` `read-symbol-opens-region`, `more-always-changes-or-says` |
| R-FOLD-9 | Given the same text, outline, annotations, policy, requests and budget, the chosen levels and the rendering are byte-identical; the view fits the budget whenever the view with every target at its floor fits, and otherwise says by how much it is over. | all | F4 | open | planned: check budget determinism |
| R-FOLD-10 | Default levels come from policy data (by kind, name, region, tag and task, with a floor and a priority) in a stated precedence; no level is fixed in code outside the built-in default policy. | U1, U5 | F5 | open | planned: check policy precedence |
| R-FOLD-11 | An annotation (summary, provides, default level, tags) is carried in the text on a marker or as a store record anchored to a range; a record shows only while its anchor resolves at the shown revision, marked with its own revision when that differs. | U1, U5, U7 | F5, F6 | open | planned: check anchored annotations across edits |
| R-FOLD-12 | A fold never hides fewer than three lines, and never costs more than it hides (R-VIEW-2 for every view). | U1 | F0 | built | `test_folding` `region-view-never-folds-short-bodies` |
| R-FOLD-13 | A view returns its folds as data (target, range, level, label) beside its text; the fold line and the request forms are one pinned rendering (R-REN), changed only by measurement. | U1 | F1, F7 | open (Sub0Squad parses the fold line with a regex) | `test_folding` checks the fold record and rendered text for a marker region |
| R-FOLD-14 | A volatile region (a store record, not in the text) folds, opens, annotates and is claimed as a marker region is, and never becomes a block in the identity index. | U1, U5 | F6 | built (`virtual_blocks.hpp`); a record's annotations are not built | `test_virtual_blocks` |
| R-FOLD-15 | Folder and file are fold targets with the five levels (FOLDING.md 11.2); opening a folder opens one level; every ancestor of a shown file shows its name line. | U1, U2, U7 | F8 | built in the library and CLI (`foldProject`); the viewer's Canvas root is open, its Whole project toggle shows files only | `test_folding` project folds (the module example, a folder root, a file root, ancestors) |
| R-FOLD-16 | Consecutive siblings in one folder, all at the lowest level and not named by the task or a request, collapse to one run line (count, first and last name, folder); a run is derived, addressable, lists its members when expanded, and is never stored or an identity. | U1, U4 | F8 | built in the library (`foldProject`; a run is derived and not stored); listing a run's members by its address is open | `test_folding` project folds (runs, minimum run, a named file leaves the run) |
| R-FOLD-17 | On a view of many files every address carries its path (`path`, `path/`, `path#target`, a run, `path LINES a-b`); line numbers are per file at every level; the view records the revision of every file it shows or names; a bare name in two files is refused naming both. | U1, U2 | F0, F1, F8 | partly built: `foldView` takes many files and each fold record carries its path and revision; folder (`src/net/`), run and root addresses are built in `foldProject` and `fold --request`; a bare name in two files is not yet refused across files | `test_folding` checks the path, revision, and range on a fold row and the addresses in project folds |
| R-FOLD-18 | A view of many files follows one total order (depth first, subfolders before files, byte-wise names: the `tree` order); the same inputs give the same bytes. | all | F8 | built in the library: `foldProject` walks subfolders first, then files, by bytes | `test_folding` project folds (`a/` before `README.md` before `a.txt`; the same bytes twice) |
| R-FOLD-19 | A view of many files costs in proportion to its open files, their ancestors and the siblings it lists or counts; no file's text is read unless it is shown above its name line; binary, sidecar and generated files stay at the lowest level by policy. | U4 | F8 | partly built: a closed folder is one row and `FoldProjectView::read` counts the files read (the shown ones only); the listing itself is `DocumentSource::list`, whole under the root, so 10^5 files still cost one listing pass; the binary, sidecar and generated policy and the metric are open. The viewer's raw project view still reads every file it shows first | `test_folding` project folds (a counting source), metric `surface-view-cost-proportional` open |
| R-FOLD-20 | A file summary is derived (always current), authored (text or store record) or model-written (a store record naming writer and the file's content id, off unless policy enables it); a summary whose content id differs from the file's is shown marked with its revision or dropped by policy. | U1, U7 | F8 (derived), F6 (records) | open: no summary exists | open: check that a stale summary is marked or dropped by policy |
| R-FOLD-21 | The one-file folding of F0 to F3 keeps a view of many files additive: names resolve within one path, the file itself is a target (name line and outline line), and the cost of a file at each level is exposed as a pure function. | all | F0-F3 | built for the per-file view | `test_folding` checks path-scoped requests, per-file line numbers and exact file cost at every level |
| R-FOLD-22 | Folding reads texts and listings only through `DocumentSource` (`read`, `list`, `resolve`), with a revision per path; identical texts give identical bytes from every implementation (git, file system, in memory, synthetic). | all | M2, F3, M4 | built for memory, worktree and both Git paths; Canvas has pinned read parity; synthetic folding and consumer migration open | `test_doc_layers`, `test_folding`, `test_git_source`, `test_filesystem_source` |
| R-FOLD-23 | The folding module depends only on `blocks`, `support`, `source` (the interface, header-only) and `layers` (data); anchors reach it already resolved to the shown revision. | all | M2 | built | `check_modules`; the closure program |
| R-FOLD-24 | Any layer and each of its items is a fold target with the five levels; the layer renderings (summary, inline detail, detail) are presets of those levels. | U1, U7 | O2 | open | `test_doc_layers` `layer-fold-levels-superset` |
| R-FOLD-25 | A view may name active overlay layers: each record placed exactly at the shown revision is written below its anchored line, in a stated order (layer, kind, column, key), capped per line; a record inside a fold is counted on the fold line; whether it opens the fold is a policy rule under the budget. | U1 | O1 | placement, ordering and counts built; policy and consumer integration open | `test_folding` checks inline order and folded overlay counts at the displayed pin |
| R-FOLD-26 | A record that does not resolve exactly at the shown revision is never written at a guessed line: a moved one is marked with its old place; a stale or unplaced one is listed in the file's footer with its revision. | U1 | O1 | built | `test_folding` |
| R-FOLD-27 | Every derived row (fold line, overlay row, footer, request line) carries no line number, is returned as data with its kind, and never reaches a file: an exact copy in an edit is removed and reported before the number-column rule. | U1 | F1, O1 | partly: removed when the caller passes the rendered rows; the string views the consumer sends return none | `test_edits` `overlay-row-never-written` |
| R-FOLD-28 | Overlay rows count in the view's cost; overlays keep within their share of the budget by demoting records to counts in a total order; the result is byte-identical for the same inputs. | U1 | F4 | open | planned: check budget determinism with overlays |
| R-FOLD-29 | Folder and file blocks are hard bounds: one contiguous edit, in any form and whatever its content, stays inside one file; an edit that would cross is refused whole, naming the bound. Blocks inside a file are soft: an edit may add, remove, split or span them. (FOLDING.md 15) | U1, U5 | E1, F8 | cross-form and FILE framing regressions pass; the surface bound test belongs to F8 | `file-bound-holds-against-content`, `surface-view-edit-stays-in-one-file` |
| R-FOLD-30 | Provisional, still open: a writer assigned or claiming a store-record volatile region has that block's bounds as the limit of each of its edits, refused the same way. (FOLDING.md 15) | U5 | F6 | built for a claim (`applyWithinClaims`); assignment without a claim is the consumer's | `test_virtual_blocks` |
| R-FOLD-31 | A writer can create a named scratch block (a virtual file, or a region of one) and write into it through the canvas; its text is in no source file, build or export, and it lasts until it is integrated or discarded. (FOLDING.md 16) | U1, U5 | after F6 | built: a virtual file (`ScratchSource`); a region of a virtual file is a volatile region of it | `test_virtual_blocks` |
| R-FOLD-32 | Creating a scratch block records who, when, what it is meant to contain and why, and is refused without what and why; who and when are recorded for every block creation the canvas sees. | U5 | after F6 | built for scratch blocks; other creations carry no record | `test_virtual_blocks` |
| R-FOLD-33 | The project view shows a scratch block's creation record and the outline of what it declares without its content being opened. | U1, U7 | F8 | built: a mounted `ScratchSource` gives each block's card as a note of its listing, which the project view prints | `test_virtual_blocks` |
| R-FOLD-34 | A workspace manifest fixes mount membership and order with an independently resolved revision per mount. Source addresses include the workspace, mount and file-local location. Duplicate relative paths and target names resolve within one mount or produce qualified candidates. | U1, U2, U7 | F8 | proved headlessly | `test_workspace_browse` tests duplicate paths and moved branch refs |
| R-FOLD-35 | Flat text and tree views share stable target IDs, levels, order, selection and coordinates. Derived rows have no editable source range. Any later edit is confined to one authorized mount, revision and file. | U1, U5, U7 | F8 | headless row and selection parity proved. Product rendering and edit routing open; the fold engine has no folder or file target to carry the rows | `test_workspace_browse` |
| R-FOLD-36 | Dependency relationships carry declaration provenance and optional configuration evidence. Shared dependencies and cycles refer to the same repository mounts. | U1, U2 | F8 | proved headlessly | `test_workspace_browse` covers unavailable, shared and cyclic package references |
| R-FOLD-37 | Closed mounts read no file bodies. An explicit open costs in proportion to the child page and selected file. Visibility is enforced before exposing counts, candidates or dependency targets. | U4, U7 | F8 | closed and hidden mounts checked in the workspace browse, not in a fold: the fold engine lists no folder, so a closed folder inside a folded canvas is open (R-FOLD-19). Cold wide-listing bound open | `test_workspace_browse` checks paged order, listed entries and file reads |

### The backbone (R-BB; BACKBONE.md section 3)

| id | requirement | serves | slice |
|---|---|---|---|
| R-BB-1 | Every change is an event; replaying the log gives the same store, byte for byte in its snapshot. | U2-U6 | B1, built: `test_store` (replay, JSON-line messages and any arrival order give the live snapshot bytes), `Sub0Canvas_Bench_metrics` (1e5 events). B1b: also from a file (`test_file_log`), without held events, and from a checkpoint plus the log's tail at every split point (`test_store`) |
| R-BB-2 | A re-derived layer reconciles by key: a new key is open, a vanished key is done by its source, and nothing is deleted. | U2, U3 | B1, built: `test_store` (a 5-turn layer, hand-written states and event counts; reopen, never duplicate) |
| R-BB-3 | An item's lifecycle is open, held, done, verified, dropped; orphaned is derived, never stored; a transition names its actor. | U2, U6 | B1, built: `test_store` (lifecycle, actor required, `orphaned` only through `isOrphaned`) |
| R-BB-4 | An inbox delivers what matched since the reader's cursor, summary first; the cursor moves only on acknowledgement. | U2, U3, U6 | B2, built: `test_inbox` (an agent sees only its subscription; the same inbox until it acknowledges, then none; a later change exactly once; two subscribers independent; acknowledge idempotent; replay, shuffled arrival and JSON lines give the same inboxes), `Sub0Canvas_Bench_metrics` (1e5 events x 1e3 subscriptions, events examined = events returned). "Summary first" is the consumer's rendering of `Inbox::items` (`layerSummary`) |
| R-BB-5 | Sub0Squad's verdict rebuilt as an inbox is byte-identical to today's. | U1, U2 | B2, built at the library level: `test_inbox` (the 5-turn layer: after each turn `layerSummary` and `layerInline` of the inbox's items equal those of `Store::items`, byte for byte, through a persistent and a fresh reader). The A/B over Sub0Squad's recorded replies (0 changed bytes) is B2's squad half and not run here |
| R-BB-6 | At most one write claim per target; a refusal names the holder and expiry; claims expire against a clock passed in; a block claim follows merges. | U2, U6 | B3 built: `test_claims` (two writers, a conflicting claim refused naming holder and expiry, expiry and release free it, renew, concurrent takes settled by merge order, replay equals live, a block claim follows a merge and a split and ends on a retirement, notes, unknown kinds survive); the claim metrics in `perf/metrics.json`; at the consumer (MS4): `b14-claim-contention`, `b14-claim-expiry`, `b14-claim-merge-order` and `b8-claim-follows-merge` in `fixtures/mock` (R-CONS-6, R-CONS-7) |
| R-BB-7 | The core reads no clock, environment, network or file: time, logs and sources come in through interfaces. | all | all; B1 built: `test_store` (no clock supplied gives no time, identical calls give identical bytes, merged events not written back); the library has no I/O includes |
| R-BB-8 | Every mutation and every read is expressible as a serialisable message, so one process can own a store and others talk to it. | U5, U6 | B1 (A10), built at the event level: `test_store` (every mutation is an event that round-trips through `eventJson`/`parseEvent`); the stdio protocol is V1 |
| R-BB-9 | Unknown event kinds and fields survive a replay untouched. | all | B1 (A7), built: `test_store` (unknown kind, envelope member and payload field survive byte for byte) |
| R-BB-10 | Exports and snapshots take a query, so what is not asked for (a private note) never leaves by default. | U3, U6, U8 | B1 (A11), built: `test_store` (a `private/` item leaves only when its tag is asked for; scoped exports keep READ numbers) |

### Sources, history and anchors (R-SRC; BACKBONE.md sections 5 and 6)

| id | requirement | serves | slice |
|---|---|---|---|
| R-SRC-1 | Adapters never compute identities; they give source anchors (revision, path, range, quote), and one resolver maps every source's anchors by the same rules. | U3 | B4, built: `test_resolver` (26 mock-attempt anchors and 24 edit-stream anchors, through a canvas document and, outcome for outcome the same, through the `RevisionIndex` over a `DocumentSource`) |
| R-SRC-2 | An anchor that cannot be resolved is shown outdated, never silently moved. | U3, U6 | B4, built: `test_resolver` (`resolved` only for the exact quote, once, in its unchanged block with its context intact; equal quotes, whitespace edits, similar text, a block left alone, a moved file are `moved` with a confidence and a reason, never `resolved`; a deleted block is `orphaned`; two mutations of the checks fail it), `Sub0Canvas_Bench_metrics` (2,000 anchors at 1e5 lines: 0 resolved at a place that does not hold the quote) |
| R-SRC-3 | A block's identity history follows it across a repository's commits, renames and moves, checked against hand-checked truth. | U3, U4 | G1: built (`test_revision_index`, `test/history.test.js`; truth in `fixtures/scenarios/g1-tinycalc`, an invented repository; real histories wait for S3) |
| R-SRC-4 | Two pending changes (PRs) touching one block are reported as a conflict before either merges. | U3 | G1, G2 |
| R-SRC-5 | Revision ids are opaque strings; a canvas's numbered revisions are one kind among others. | U1, U3 | B0 (A1): written (`revisionId`), read; G1: a `Canvas` as a second `DocumentSource` (test adapter), the same index over both |
| R-SRC-6 | Anchors may span a range (start and end line and column). | U3, U5, U8 | B0 (A3): written from compilers' ranges, read |
| R-SRC-7 | Nothing is written back to a source without the consumer's confirmation; a rejected proposal leaves no trace there. | U3, U6 | G5 |
| R-SRC-8 | Tests read captured data; no test uses the network. | all | all (G1: `fixtures/git`, captured plumbing output; the live-git test runs only local repositories it builds) |

### Scale (R-SCALE; SCALE.md)

| id | requirement | serves | slice |
|---|---|---|---|
| R-SCALE-1 | Cost is proportional to what is touched (paths viewed, anchored, subscribed to or changed), never to the repository. | U4 | S0-S4 |
| R-SCALE-2 | The budgets of SCALE.md section 6, once measured, hold at 10^5, 10^7 and 10^9 lines (locally, label `timing`). | U4 | S0, S1: S1 built, at 10^5 only (SCALE.md 6.3: all time budgets met; 319 of 200 bytes a block, an xfail) |
| R-SCALE-3 | Identity allocation needs no global counter: shards and per-path replays allocate without coordinating. | U4 | S1 (A16): built: birth ids, `test_block_index`; S4 (A2) |
| R-SCALE-4 | Sketch-based candidate search loses no identity that the exhaustive rule keeps, on the synthetic corpus. | U4 | S2 |
| R-SCALE-5 | Every path is classified before it is parsed; binary files get no blocks, and data and sidecar files are indexed only when the document's policy asks. | U4 | D0, S1 |
| R-SCALE-6 | Per-blob tables are shared by every clone and worktree of a repository on one machine; an extra clone costs only its own small state. | U4, U12 | S1 (A19): partly: the index is keyed by content id and caches an analysis per (path, content id), per index; the shared per-user cache is not built |
| R-SCALE-7 | A missing object (partial or shallow clone) makes an answer unknown, never an error; the view still renders. | U4, U3 | G1 (A20): built (`FileText::unknown`, `Replayed::unknown`, `historyCut`; a missing text, a missing tree, a shallow and a partial clone) |
| R-SCALE-8 | A trunk merge costs in proportion to the paths it changed and the open changes whose footprints it meets, not to the number of open changes. | U4, U12 | S4, P1 |
| R-SCALE-9 | Per-path history never walks commits that did not change the path (git's changed-path filters, or an equivalent index). | U4, U3 | G1 (A21): built (one `git log -- <scope>`; a replay reads and applies only the revisions it lists; exact metrics `history sparse scope`) |

### Change views (R-CHG; CHANGE_VIEWS.md, U12)

| id | requirement | serves | slice |
|---|---|---|---|
| R-CHG-1 | A change's footprint is the set of blocks its diff modifies, resolved at its merge base and carried to the viewed revision. | U12, U3 | P0 |
| R-CHG-2 | Overlap and conflict are relations between blocks, never inferred from shared files alone; shared files are reported only as a count. | U12 | P1 |
| R-CHG-3 | Every derived lineage link (carved from, supersedes, integrates, duplicates, depends on, ports) carries its evidence, a confidence and the policy version that made it; an author's statement overrides it, and both are kept. | U12 | P2 |
| R-CHG-4 | Each hunk of a spike is in exactly one of landed, in flight, not carved, obsolete or dropped, against the target branch. | U12 | P2 |
| R-CHG-5 | A rewritten carve-out still matches its spike hunk (patch id, or same block with similar text) at the recall P2 states. | U12 | P2 |
| R-CHG-6 | A topic view opens summary first within its budget, whatever the number of changes and files in the topic. | U12, U7 | P3 |
| R-CHG-7 | Changes need no forge: local branches, stacks and worktrees are changes from the git adapter alone. | U12 | P0 |
| R-CHG-8 | Nothing is created at a forge or tracker (a branch, a pull request, a closure) without the consumer's confirmation. | U12 | P5 |
| R-CHG-9 | A private proving ground publishes only anonymised numbers; no name, path, title or link of its source enters this repository. | all | all |

### Editors, collaboration and exports (R-ED, R-COL, R-EXP)

| id | requirement | serves | slice |
|---|---|---|---|
| R-ED-1 | An editor's margin shows the layers of what is open, and they follow a function moved by an edit. | U5 | E1 |
| R-ED-2 | Nested blocks and their kinds are available for an editor's outline. | U5 | D0 |
| R-COL-1 | Every comment survives the author's later edits on the right block; a reviewer's inbox lists exactly the unaddressed ones. | U6 | C1 |
| R-COL-2 | Replies to a comment are items linked to it (a thread), with no mechanism of their own. | U3, U6 | B1 (A5), built: `test_store` (a thread is `repliesTo` links and the reverse index) |
| R-EXP-1 | The issues layer exports as SARIF with every location and a fingerprint equal to the item's key. | U8 | later |
| R-EXP-2 | Numeric per-block data (coverage, churn, durations) rides on items without a mechanism per metric. | U8 | B1 (A4), built: `test_store` (item `data` kept verbatim, a change of it is a change of the item) |

### The authoring tool (R-AUTH; AUTHORING.md, U7)

| id | requirement | serves | slice |
|---|---|---|---|
| R-AUTH-1 | Every view is bounded by attention, not data: it takes a scope and a budget and returns a summary with counts, the first few in full, and cursors for the rest; nothing loads a whole log or history. | U7, U4, U2 | V0-V2; the query half built at V1a-q (`test_query`: scoped, bounded answers, nodes visited as a metric); the review inbox and list are paged (`test_review_commands`) |
| R-AUTH-2 | Opening the tool shows what needs the reader (their inbox, changes since they last looked); history is a drill-down. | U7 | V2 |
| R-AUTH-3 | A comment is anchored to a block and to the selected text; after edits it stays on the right text or is shown outdated, never moved silently. | U7, U6 | V1, V3; the resolver half is B4, built (`test_resolver`: whitespace, similar text and a rewritten block are flagged, the context pair tells equal quotes apart) |
| R-AUTH-4 | A thread is items linked to the comment; addressing (`done`) and accepting (`verified`) are state changes that name their actor and reason. | U7, U6 | V1; the command half is built (`test_review_commands`) |
| R-AUTH-5 | An agent reads its inbox and replies through the same commands a person's page uses; no agent-specific mechanism. | U7, U2 | V2; the handler and the agent's command line are built (`test_review_commands`, `test_review_cli`, the [agent smoke](TESTING.md#the-agent-smoke)); a page calling the same handler is not |
| R-AUTH-6 | Saving from the page is a transaction against the revision shown: a concurrent edit is rebased or refused, never overwritten. | U7, U6 | V3 |
| R-AUTH-7 | Only allowlisted local commands run from the tool; their results become a checks layer. | U7 | V4 |
| R-AUTH-8 | A push happens only after an explicit confirmation each time, and through the repository's own gate. | U7 | V4 |
| R-AUTH-9 | The server listens on loopback only and refuses requests without the session's token. | U7 | V1 |
| R-AUTH-10 | A scripted scenario (actors, commands, expected views) replays deterministically against the same protocol and is the test of every authoring slice. | U7, U6 | V1-V5 |
| R-AUTH-11 | The viewer still opens a folder of snapshots read-only from `file://`. | U7, U1 | V0 |
| R-AUTH-12 | An update from another actor reaches an open page as events that change only what they name; the reader's scroll, selection, open folds, expanded tree and unsent input are never reset by one, and a selection changed underneath is marked, not replaced. | U7, U6, U2 | V1a |
| R-AUTH-13 | A click costs what is on screen, not what is loaded: lists render a window of rows, and no pane is rebuilt when nothing it shows changed. | U7, U4 | V1a |
| R-AUTH-14 | A text is sent to the page once, by content id; a later turn or view sends only the texts the page has not seen. | U7, U4 | V1a; the format half is built at B0 (R-FMT-5); the query half (`file` by content id, `have`) at V1a-q |
| R-AUTH-15 | Every viewer interaction has a latency budget (AUTHORING.md section 3.2), measured at the reference scale by a scripted local benchmark and recorded with the machine; a change that breaks a budget says so. | U7, U4 | K0 |
| R-AUTH-16 | The query protocol is versioned (`query-1`), pure (JSON in, JSON out, no transport), and bounded: page sizes, response bytes, scan length and request size are policy data; every answer names the position it was computed at; every failure is a structured error; unknown members are ignored, echoed or rejected by policy. | U7 | V1a-q: `test_query`, docs/QUERY.md |
| R-AUTH-17 | The bundle is every query answered at once: the snapshot and the query answers are written through one projection definition (review D11), proved by reading every mock turn's files, texts, blocks, layer items and events back through the queries alone. | U7 | V1a-q: `test_query` (52 mock turns) |


### Pinned and unpinned views, sessions (R-PIN; VIEWS.md)

Checked by `test_views_sessions` (hand-written truth) unless the status says otherwise; metrics are the `session` keys of `perf/metrics.json`.

| id | requirement | status | check |
|---|---|---|---|
| R-PIN-1 | Every read through a pinned view returns the same bytes until the view is re-pinned, whatever is written meanwhile. | built (first version) | `test_views_sessions`: file, a file born later, store events above the pin |
| R-PIN-2 | An edit through a pinned view is rebased over non-overlapping changes since its base, or refused naming the other actor and revision. | built | B8/B14 scenario: two land, the overlapping one is refused naming `t/alice` r2, its work kept; the canvas's own refusal agrees; at the consumer (MS5): `b8-pinned-workers-land` in `fixtures/mock` (R-CONS-8) |
| R-PIN-3 | `since` on a pinned view returns a brief within its scope and changes nothing; a pinned view never receives pushed events. | built | exact brief bytes with the overlap; record unchanged; `openChannel` refuses naming the pin; at the consumer (MS5): the `since` step of `b8-pinned-workers-land`, which also checks the canvas, the session log and the pending work are unchanged |
| R-PIN-4 | Advance returns a rebase report, and re-anchors held anchors with authority following the resolution. | built | partial and `atomic` over one conflict and one clean hunk; a shifted exact anchor gets current coordinates; ambiguous or unverified ranges stay non-editable |
| R-PIN-5 | A fork records parent, position and fingerprint; addresses issued to one branch are refused in the other; a mismatched checkpoint is reported. | built | `fork`, `resolve`, `checkFingerprint` |
| R-PIN-6 | A refresh in any form, applied to the view's old state, gives the view's new state (compacted and full agree on the end state). | built (compacted and full proved by replay; brief and elided carry no state by design) | revert dropped from the net form; hand-built delta, exact bytes of all four forms; at the consumer (MS5): `b14-tip-worker-four-forms` refreshes a real two-edit history in all four forms and checks each delta against the canvas's text (R-CONS-9) |
| R-PIN-7 | A refresh's cost is proportional to the changes in scope; `brief` is bounded independently of edit size. | built | events visited 100 of 1e4; brief 355 B at 20 edits and at 1,020 edits (metrics) |
| R-PIN-8 | A channel resumes from its position without loss or duplicate, coalesces under back-pressure and says so, and answers `gone` past what is held. | open: the channel is not built; a pinned view's refusal is | `openChannel` |
| R-PIN-9 | Views and their positions replay from the log to the same state. | built | replay into a second store equals the live records; resume over the replayed log; 1e4-event replay metric |
| R-PIN-10 | A session is the only holder of views; one session cannot read another's pending edits or overlays, only published state. | built | two-session isolation test |
| R-PIN-11 | A resumed session has the same views and positions it had (pending edits are not durable). | built | resume over a replayed log |
| R-PIN-12 | Quotas (views, pending bytes, subscriptions) refuse with a structured error naming the limit; expiry follows an injected number; identity and capabilities come from the caller. | built | quota, capability and expiry tests |
| R-PIN-13 | Presence never reaches the durable log. | built (`PresenceTable`; a store takes no `presence@1`) | the presence case of `test_views_sessions` |
