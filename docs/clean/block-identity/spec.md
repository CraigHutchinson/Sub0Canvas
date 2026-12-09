# Spec: block identity

What is promised about the id a block carries, how it follows the text, and the two things that travel with it: the changed lines of a block and bodies named
by their content. Rules are marked `[built: T]` (code and a test), `[built, no test]` or `[planned]`.

| key | test |
|---|---|
| T1 | `lib/tests/test_doc_layers.cpp` |
| T2 | `lib/tests/test_block_index.cpp` |
| T3 | `lib/tests/test_corpus.cpp` |
| T4 | `lib/tests/test_hunks.cpp` |
| T5 | `lib/tests/test_body_store.cpp` |
| T6 | `test/snapshot.test.js` |
| T7 | `lib/tests/test_resolver.cpp` |

## 1. Vocabulary

* **Index** (`BlockIndex`): every block of a document and what has happened to each id.
* **Block**: id, path, name, signature, first and last line (1-based, inclusive). Which parts of a file are blocks is [block discovery](../block-discovery/spec.md)'s.
* **Live**, **retired** (gone from the text), **merged** (retired, with a successor), **unplaced** (without a block because the reader or the setting changed).
* **Turn**: the number later events are stamped with.
* **Birth revision**: the name of the revision a block first appears in, as the caller gives it.

## 2. Ids

* **S1** An id is `b` and 12 hex digits. It is opaque: compare it, never read it. [built: T2]
* **S2** A new block's id is a hash of the birth revision, the path, the signature and the place among identical births in that update. The same inputs give the same id on every machine. [built: T2]
* **S3** `sub0canvas snapshot` and the history replay give `kStartRevision` for what is there where they start (a window that cuts the path's history, or a commit with no parent) and each other commit's id. One revision read on its own gives `kStartRevision`. With no birth revision at all, the turn number stands in. [built: T6; the single revision: `test_browse_query` "S3"]
* **S50** Two such replays give a block the same id when both replay the commit that adds it, or both start after it was added and its file path and signature did not change between the two starts. Otherwise its ids may differ (plan P1). A block not yet committed gets another id once committed. [built: T6; an uncommitted block's other id: T6 (`a commit gives the same block ids however the replay reaches it`); a changed path or signature only says the ids "may differ", a licence and not a rule, so nothing is pinned]
* **S4** Identical declarations born together get different ids. [built: T2]
* **S5** An id, live or retired, is never given to another block. [built: T2]

## 3. Carrying an id through an edit

An index is fed each file's whole new text. It compares texts only, so a one-symbol edit and a whole-file rewrite follow the same rules.

* **S6** The same text again does nothing. [built: T2]

A block of the new text takes, in this order:

| rule | takes the id of | recorded as | mark |
|---|---|---|---|
| **S7** | an old block of the file with the same name and signature | `kept`, detail `edited`, only when its text changed | [built: T1] |
| **S8** | the old block of the same name, when that name is on one unmatched block on each side | `resigned`, detail the old signature | [built: T1, T2] |
| **S9** | the old block of the file with the most similar body, 0.5 or more; the best pairs first | `renamed`, detail the old name | [built: T1, T2] |
| **S10** | a retired id with the same signature and name (this file's held ids first): from its own file with any body, from another only with a body 0.5 or more similar, or the same few tokens, never an empty or unread body; else a body 0.8 or more similar. An unplaced id comes back only in its own file, one held by a setting never by similarity alone (moved to another file, it also needs the body it was held with), and a change of reader or setting looks only in the same file | `revived`, detail the file it left | [built: T1, T2; file order among held ids and an unplaced id never leaving its file: `test_block_index`; a change of reader looking only in the same file for a retired id where the declaration matches: `test_block_index`; the same restriction on the similarity path, and a held id never coming back by similarity alone: `test_block_index`] |
| **S11** | none: a new id | `added` | [built: T1, T2] |

An old block no new block took is:

* **S12** **merged** into a live block of any file that holds 0.6 or more of its tokens; its id then resolves to that block. [built: T1, T2]
* **S13** otherwise **retired**; what is attached to it is an orphan, never re-pointed. [built: T1]
* **S14** A block moved to another file keeps its id only when the old file is updated before the new one. The other order gives it a new id; the old one is recorded as merged or retired. A change of several files is given as one `update`, which orders them itself. [built: T2]
* **S15** The `update` of a change, which `snapshot` and the history replay use, takes removed files first, then changed files by whole-file growth, the one that shrank most first. A move keeps its id when the file that gave the block grew less than the one that took it. [built: T6, T2]
* **S16** A split keeps the original's id and the new part gets its own. [built: T1]
* **S17** There is no call to remove or rename a file: update the old path with empty text. [built: T3]

### What is compared

* **S18** Similarity is the shared share of two sets of tokens: identifiers and numbers (`.` joins them) outside string and character literals, from below the signature line (a one-line block: the whole line). `//` ends a line; no other comment form is recognised, and a `'` opens a literal even in a comment or a digit separator. [built: T2]
* **S19** A body of fewer than 3 tokens is never compared. [built: T2]
* **S20** A signature is the declaration line with runs of space collapsed and a trailing `{` removed. A line break in place of a space is not an edit; other changes of spacing are, and splitting the declaration line changes the signature. [built: T2]

## 4. A change of reader or of setting

* **S21** A path is read again at its next update after the language registry changes, even with the same text. [built: T2]
* **S22** When the provider or language of an unchanged file changes, blocks pair by signature on the same declaration line, then by the rules of section 3 among blocks whose lines overlap. [by line: T2 and `test_block_index` (a reader change keeps the twin on its own line); the second step: `test_block_index` (a renamed block carried by overlap)]
* **S23** An old block the new reader does not make is **unplaced**: no live span, no retirement event, eligible to return in the same file. Once an edit removes its declaration it is retired, with an event. [built: T2]
* **S24** When the text changes in the same update, a block whose declaration line is still written is held the same way; one whose line is gone is retired or merged. [built: T2]
* **S25** Each such update adds a reconciliation record: path, language, old and new provider, turn, the ids carried, added and unplaced, and the identity kinds and depths before and after. [built: T2]
* **S26** What a change of the identity setting does is [block discovery spec 7.3](../block-discovery/spec.md#73-what-a-change-of-setting-does). A file whose text cannot be had is reconciled at its next update. [built: T2]

## 5. Reading the index

* **S27** `resolve(id)` is the live block, following merges; nothing for an orphan or an unplaced id. [built: T1, T2]
* **S28** `unplaced(id)` says the id is held, so its items belong by path and line. [built: T2]
* **S29** `at(path, line)` is the smallest live block holding the line, or nothing. [built: T1, T2]
* **S30** `blocks(path)` is in file order; `all()` is in path order. [built: T2]
* **S31** `named(name)` matches a block's qualified or local name exactly. [built: T2]
* **S32** `events()` is every event in order. `blockHistory(index, id)` adds the events of ids merged into it. [built: T1]
* **S33** `literals(path)` is the string literals of each live block, read from the text; empty when the text cannot be had. [built: T2]

* **S51** The history's anchor resolver finds a stored anchor whose block id the replay never gave from its revision and line. The published-snapshot resolver does not; it falls back to the quote. [built: T7]

## 6. Text the index reads back

* **S34** With no `TextSource` the index keeps each path's current text. With one it keeps none and asks by path and its own 64-bit text id (`BlockIndex::textId`, not a git blob id), the same on every machine. [built: T2]
* **S35** Both give the same decisions. [built: T2]
* **S36** A text the source cannot supply is never an error: the blocks that needed it are not renamed or merged. [built: T2]
* **S37** Set the source before the first update. It is not owned and must outlive the index and its copies. [a duty of the caller, which nothing checks]
* **S38** A copy is independent of its original. The two share a string pool: do not update them on different threads at once. [independence built: T2; the threads are a duty of the caller]

## 7. In a snapshot

`layered-doc-1` carries `blocks`, `retired` (id, path, name, `mergedInto`; unplaced ids left out), `eventsFrom` and `events`, and under `index` the
`outliners`, `reconciliations` and, when set, `identity` and `identityDepth`. `index.coverage` is [block discovery](../block-discovery/README.md)'s.

* **S39** `events` holds those since the snapshot before, starting at `eventsFrom`. [built: T1]
* **S40** An event of a block present in both revisions may carry `hunks`, and the turn `diffHunks` (section 8). [built: T4]
* **S41** A retired record is dropped only when its id comes back. [built: T2]

## 8. Changed lines of a block

`parseHunks` reads `git diff -U0 --no-renames`; `mapHunks` places the hunks in one file's blocks.

* **S42** A span is `[oldStart, oldLen, newStart, newLen]`, with line 1 the block's first line at that revision. A length of 0 is an insertion or deletion after the start line. [built: T4]
* **S43** Only a block present at both revisions takes spans; a hunk crossing two blocks is clipped to each and counted once. [built: T4]
* **S44** `total` is the hunks of the diff and `outside` those in no block. A snapshot gives a block spans only when the turn has an event for it; hunks only in blocks with none (a spacing-only edit) are counted as `unshown`, which is written when it is not 0. [built: T4, T6]
* **S45** A path git quotes in its patch header (a tab, a quote, a backslash or a control byte in it) is read back, so it has its spans. [built: T4]

* **S52** The viewer's block history reads an event's spans as `hunks` and `edit`: `rewrite` when a span covers the whole block, `partial` otherwise, nothing where not measured. [built: T6]

## 9. Bodies by content

Held here until their blocks are captured: `contentId` belongs to the foundations block, `BodyStore` to capture and lifetime.

* **S46** `contentId(text)` is git's blob id of those bytes. [built: T1]
* **S47** `BodyStore::put` keeps a body once and returns its content id; `get` returns it byte for byte. [built: T5]
* **S48** `get` returns nothing for a body not held or a string that is not a content id, and a file store also for a body that no longer has its id. [built: T5]
* **S49** Nothing removes a body. [built: no call does]

## 10. Limits

| limit | value |
|---|---|
| similarity to rename, to revive, to merge | 0.5, 0.8, 0.6 |
| smallest body compared | 3 tokens |
| id | 48 bits |
| merges followed from one id | no limit short of the number of retired ids |
| distinct identity settings in one index | 65,535 |

## 11. Not provided

* Saving an index and loading it again: ids and retired records live as long as the index.
* Dropping old retired records.
* Following a line that is outside every block.
* Items, layers and where an anchor points: other blocks.

## Requirements

Which rules meet each need of [REQUIREMENTS.md](../../REQUIREMENTS.md); `open` names what is not met. Checked by `tools/trace/`.

| requirement | rules | open |
|---|---|---|
| R-ID-1 | S11, S29 |  |
| R-ID-2 | S7 |  |
| R-ID-3 | S7, S32 |  |
| R-ID-4 | S7 to S9 |  |
| R-ID-5 | S16 |  |
| R-ID-6 | S12, S32 |  |
| R-ID-7 | S13 |  |
| R-ID-8 | S10 |  |
| R-ID-9 | S10, S14, S15 | |
| R-ID-10 | S7 |  |
| R-ID-11 | S1 |  |
| R-ID-12 | S2, S3, S50, S51 | plan P1 |
| R-ID-13 | S10 | plan P10: the same file |
| R-ID-14 | S42 to S45 | |
| R-BLK-10 | S21 to S25 |  |
| R-FMT-4 | S39 |  |
| R-SCALE-3 | S2 |  |
| R-SCALE-7 | S36 |  |
