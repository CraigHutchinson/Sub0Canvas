# Using the provider seam

A host mounts the viewer and gives it one source: files, an event provider or a repository source. Nothing is built or installed; the scripts are in `src/`, in
the order [index.html](../../../index.html) loads them.

## 1. Choose what to give

| you have | give `mount` |
|---|---|
| snapshots as files | nothing, then `load(entries)`; or `bundle: url` |
| documents that are published as work goes on | `provider` |
| a repository to read on demand | `repository` |

Mounting, the page slots and the route are the viewer shell's ([VIEWER.md](../../VIEWER.md)).

## 2. The standalone page

[`src/boot.js`](../../../src/boot.js) picks the source from the address.

| address | opens |
|---|---|
| `?live=1` | the local server's live event source, polled every second |
| `?archive=1` | its archive, read once |
| `?repo=NAME[&rev=REV][&backend=libgit2]` | a repository; `rev=worktree` for the working tree |
| `?bundle=URL` | one file of snapshot entries |
| `?extension=fixture` | the demo with the fixture extension |

`prefetch`, `trace` and `replay` are for the walk benchmark. The local server prints a link with its token after `#`; open that link.

## 3. An event provider

The smallest one is two functions; the page shows the document and does not poll. `snapshot` is the text of one `layered-doc-1`
turn ([LAYERED_DOCUMENT.md](../../LAYERED_DOCUMENT.md)).

```js
const provider = {
    manifest: async () => ({ documents: [{ id: 'work', sequence: '1' }] }),
    document: async () => [{ path: 'work/layers/turn-1.json', text: snapshot }],
};
```

Add `changes` to be followed. From `test/provider.test.js`, a last page and a continuation:

```js
const page = (final, documents, entries = []) => ({ next: null, frontier: final, documents, entries });
// { next: 'continuation', entries: [beat('lane-b', 3)] }
```

* Give `documents` on the last page only when they changed, as the complete set.
* A new `sequence` is what makes the page fetch a document again.
* Answer `{code: 'gone', field: 'cursor'}` when your pages expired, `field: 'frontier'` when the receipt did, and supply a `frontier` in the manifest.
* A thrown error with `code`, `field` and `status` members is how you refuse (S12).

A server that speaks the family's request envelope needs no code:
`S0CanvasProviders.createHttpProvider('/rpc', { schema: 'canvas-event-provider-1', members: { source: 'live' }, fetch: S0Session.fetch })`.
`S0Session.fetch` adds the local server's token; without it that server answers 401.

## 4. Growing text

Declare each feed in `manifest.feeds`, and again in `changes` when the set changes. From `test/provider.test.js`:

```js
{ kind: 'text@1', key: 'run/a/call-1', label: 'Lane A' }                                   // declaration
{ key, phase: 'thinking', thinking: { offset: 0, text: 'π' } }                              // the next read asks from 2: bytes, not characters
{ key, phase: 'answering', thinking: { offset: 7, cut: true, text: 'é' } }                 // 5 bytes were dropped
{ key, phase: 'ended', answer: { offset: 4, text: ' done' }, record: { document: 'work', layer: 'control', key } }
```

## 5. A repository source

Implement `open`, `tree`, `file` and `blocks` (spec section 5), or use the local server's:

```js
const source = S0CanvasProviders.createBrowseProvider({ repo: 'self', rev: 'worktree', fetch: S0Session.fetch });
S0CanvasViewer.mount(document.body, { repository: source });
```

Give `textId` on `file` and `blocks` replies if your files can change: it is how a mixed read is caught (S27), and what lets a text be kept (S26).

## 6. Commands

A source offers an edit by listing `document.edit` as available in `commands`. `S0Commands.perform(source, command, request, confirm)` does the whole
exchange; from `test/commands.test.js`:

```js
const request = replaceLines('a.txt', 'abc', 1, 1, 'x');
const answer = await perform(source, 'document.edit', request, async (summary) => window.confirm(summary.title));   // null when declined
```

## What is not supported

* A push from the source: the page polls.
* Another origin: both HTTP sources send same-origin requests only. Serve the page and the source together.
* Code from a source: contributions are data ([views and extensions](../views-and-extensions/consumer.md)).
