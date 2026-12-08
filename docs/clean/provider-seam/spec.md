# Spec: the provider seam

What the viewer's page asks of a source, what it accepts back, and what it does when a reply is wrong, late or refused. What a source's server promises is not
here: the wire protocols are in [QUERY.md](../../QUERY.md). Rules are marked `[built: T]` (code and a test), `[built, no test]` or `[planned]`.

| key | test |
|---|---|
| T1 | `test/provider.test.js` |
| T2 | `test/commands.test.js` |
| T3 | `test/view-shell.test.js` |
| T4 | `test/serve.test.js` |

## 1. Vocabulary

* **Event provider**: an object that serves documents as they are published, with the events and layers beside them.
* **Repository source**: an object that serves one pinned commit or working tree, a folder and a file at a time.
* **Cut**: documents, layers and events as of one point. **Frontier**: the receipt that names the point, as a `frontier-1` JSON string.
* **Commit**: the call that hands a cut to the page. Not a git commit.
* **Feed**: a growing text, named by a key.
* **Pin**: a string that names a cut so it can be read again.

## 2. The event provider

An object of async functions. `manifest` and `document` are required; `changes`, `live`, `state` and `transcript` are optional.

| function | given | answers |
|---|---|---|
| `manifest` | `signal`, `pin?` | `documents`, `frontier?`, `feeds?`, `pin?`, `layerCut?`, `layerProblem?`, `extensions?` |
| `document` | `id`, `sequence`, `signal` | an array of `{path, text}` |
| `changes` | `frontier`, `cursor`, `signal`, `layerVersion?` | `entries`, `next`; on the last page also `frontier` and any of `documents`, `feeds`, `layerCut`, `layerProblem`, `extensions`, `pin`, `at` |
| `live` | `key`, `offsets`, `signal` | `key`, `phase`, `thinking?`, `answer?`, `record?`, `usage?`, `more?` |
| `transcript` | `key`, `offsets?`, `signal` | `key`, `title`, `version`, `thinking?`, `answer?`, `more?` |

`state` serves the activity projection the page follows; its replies are the viewer shell's.

* **S1** `documents` is a list of `{id, sequence}`: `id` a non-empty string used once, `sequence` a non-empty string or a safe integer. The sequence is the document's version, and is not its turn number. [built: T1; the refusals: built, no test]
* **S2** A refresh fetches a snapshot only when its document's sequence differs from the one held; after S7 or S12 every snapshot is fetched again. A sequence that is not current, asked for by the page, is fetched each time. [built: T1; the earlier sequence: built, no test]
* **S3** All documents of a cut form one set of entries, and two with the same path are refused. [built, no test]
* **S4** `changes` is read page by page while `next` is a string, which must not repeat. The last page has `next: null` and a `frontier-1` string, which is passed back as it came, so 64-bit values stay exact. [built: T1; the repeated token: built, no test]
* **S5** The page receives a cut only when every event page and every snapshot it names has arrived. A refresh that fails commits nothing but the withdrawal of S12, and the next one asks from the same frontier. [built: T1]
* **S6** `{code: "gone", field: "cursor"}` on a later page starts the pages again from the same frontier, once. [built: T1]
* **S7** `{code: "gone", field: "frontier"}` reads the manifest again, which must give a `frontier`, and fetches every snapshot again. [built: T1]
* **S8** One refresh runs at a time; a second call gets the same promise. After `close`, the signal is aborted and a late reply is ignored. [built: T1]
* **S9** Without `changes` the manifest is read once: nothing the source publishes later is seen until the reader is made again. [built, no test]
* **S10** `layerCut` is `null` or `{document, sequence, version, layers}`, each layer a list of items with a string `id` and a list of `anchors`. It is shown only while the document it names is at that sequence. [built: T1; the item check: built, no test]
* **S11** `extensions` replaces what the source contributes ([views and extensions](../views-and-extensions/spec.md)). A manifest read again that names none removes them. [built: T1, T3]
* **S12** A refusal (`code` `not-found` or `forbidden`, or status 401, 403 or 404), a refused pin (`field: "pin"`) or a snapshot that is `gone` (`field: "sequence"`) drops the reader's documents, feeds and layers, and the next refresh reads the manifest. A source already on the page stays there, marked as no longer readable (a notice, and `data-stale` on the `app` part), until it is read again or replaced; a refused pin takes its cut off the page. A lost connection marks nothing. [built: T1, T3]
* **S13** The page asks again 1,000 ms after a refresh when the provider has `changes` or `live`; the host sets the time, and 0 stops it. [built: T3; the time and 0: built, no test]

## 3. Feeds and transcripts

* **S14** A feed is declared as `{kind: "text@1", key, label}`; another kind is ignored. A provider that declares one must have `live`, and a bad or repeated key refuses the refresh. [built: T1; the refusals: built, no test]
* **S15** Each channel (`thinking`, `answer`) is read from its own offset, in UTF-8 bytes, and a reply is added only whole: one with another key, a wrong offset or a bad phase adds nothing and the same offsets are asked again. [built: T1]
* **S16** A reply may skip ahead only with `cut: true`, and the page records how many bytes were omitted. [built: T1]
* **S17** A phase is `waiting`, `thinking`, `answering` or `ended`, and `ended` is final. `record` `{document, layer, key}` comes only with `ended` and its key is the feed's. A feed that is ended, has its record and says no `more` is not read again. [built: T1; `ended` being final and the record's checks: built, no test]
* **S18** At most 4 feeds are read at once. [built: T1]
* **S19** A feed that is no longer declared is dropped; one refused (as in S12) loses its text and starts again from 0; one that fails otherwise keeps its text and shows the error. [built: T1]
* **S20** A transcript reply has the key asked for, a `title` and a non-empty `version`, and never a cut; a later page of another version is refused. [built, no test]
* **S21** A saved transcript of a replay file is served in pages of at most 65,536 bytes that never split a character, and a text the file does not hold is refused by message. [built: T3; the page size: built, no test]

## 4. Over HTTP, and pins

* **S22** `createHttpProvider` needs a `schema` string. Each call is a same-origin `POST` of `{...parameters, ...members, schema, op, id}` that does not follow redirects. [built: T1; same origin and redirects: built, no test]
* **S23** A reply must repeat `schema`, `op` and `id`, and an accepted one carries `ok` and `at`; a refusal becomes an error with `code`, `field`, `message` and the status. A failing HTTP reply that does not repeat them keeps its message and status. [built: T1; the mismatches: built, no test]
* **S24** `pinnedProvider` adds `pin` to `manifest`, `document`, `changes`, `state` and `transcript`, and has no `live`. A manifest that does not name the pin asked for is refused. [built: T1, T3; the manifest check: built, no test]

## 5. The repository source

| function | given | answers |
|---|---|---|
| `open` | `signal` | `revisionId`, `at?` (`at.worktree` for a working tree) |
| `tree` | `path`, `cursor?` | `entries`, `next` |
| `file` | `path`, `offset?` | `text`, `textId`, `next?`, `binary?`, `oversized?` |
| `blocks` | `path`, `cursor?` | `entries`, `next`, `textId?`, `language?`, `support?` |

Optional: `close`; `fold` (a file folded by the source); `commands`, `prepare`, `run`; `presence`, `peers`.

* **S25** A folder or a file's blocks are read page by page until `next` is absent or null, and two askers of one folder share the read. [built: T3; sharing: built, no test]
* **S26** A text with a content id is kept by it and not fetched again for it; one without is not kept. A binary or oversized file has no blocks. [built: T1, T3; binary and oversized: built, no test]
* **S27** A text and its blocks are of one version: a page that names another `textId`, or a later page the file no longer reaches (`bad-cursor`, or `bad-request` on `offset`), starts the file again, and after 3 tries it is refused as still changing. This needs the `textId` on `file` and `blocks`. [built: T1]
* **S28** The local server's source (`createBrowseProvider`) holds one session and one view. When the server has closed either, it opens them again, once for each request: at the same commit, or the working tree as it then stands. [built: T3; the working tree: built, no test]

## 6. Commands

* **S29** A command is prepared, shown to the reader and run only when they confirm; declined, nothing runs. [built: T2]
* **S30** Each request has a 32-digit random name. A run whose answer was lost (an error with no `code`) is sent once more under the same name; a refusal is not. [built: T2]

## 7. The page's token

* **S31** A token given as `#token=` is taken out of the address, kept for the tab, and sent as `x-sub0canvas-token` on requests to the page's own origin only, whether given as an address or a `Request`. [built: T4]

## Requirements

Which rules meet each need of [REQUIREMENTS.md](../../REQUIREMENTS.md); `open` names what is not met. Checked by `tools/trace/`.

| requirement | rules | open |
|---|---|---|
| R-SEAM-1 | S4 to S8, S10 |  |
| R-SEAM-2 | S27 |  |
| R-SEAM-3 | S15 to S19 |  |
| R-SEAM-4 | S12, S19, S24 |  |
| R-SEAM-5 | S29, S30 |  |
| R-SRC-7 | S29 | the server's half is agent review's |
| R-AUTH-9 | S31 | the server's half |
| R-AUTH-14 | S2, S26 |  |
