# Design: the provider seam

## Parts

| part | does | does not |
|---|---|---|
| `createProviderReader` (`src/provider.js`) | turns an event provider into whole cuts and feed states, and holds the frontier | touch the page, set timers or know a server |
| `createRepositoryReader` | reads every page of a folder or a file, once by content id | decide what to open |
| `createHttpProvider`, `createBrowseProvider` | bind the two shapes to the local server's `/rpc` | check what a document means |
| `pinnedProvider`, `createReplayTranscriptProvider`, `createWalkProvider` | the same shapes over a pin, a replay file and a benchmark's capture | |
| `src/commands.js` | the page's half of a command | decide who may run one |
| `src/local-session.js`, `src/boot.js` | the page's token and what its address opens | mount logic |
| `src/view.js` (viewer shell) | polls, draws a commit, shows feeds | check a provider's replies beyond what the reader did |

Flow: source → reader (checks, pages, joins) → `commit` or `updateFeeds` → the shell's state → the page.

## Decisions

**D1. The seam is plain functions, not a transport.** A host supplies an object; HTTP is one implementation. Against: each host that is not on HTTP writes its own
functions. The alternative, a fixed URL scheme, would tie the viewer to one server.

**D2. Whole cuts only.** The reader holds events until the last page and every snapshot are in, so the page never shows a document with another point's layers.
Against: one slow snapshot delays the events.

**D3. The frontier is an opaque string.** JSON numbers in a browser cannot carry a 64-bit Lamport value, so the receipt is never decoded and sent again.

**D4. Poll, one refresh at a time, 4 feeds at once.** No push channel is required of a source, and the limit leaves the browser's connections for changes and
activity.

**D5. A changing file is read again rather than locked.** A working tree cannot be locked by a reader; the content id on each page tells whether the pages belong
together. Against: a file written continuously is refused after 3 reads.

**D6. The same request name on a retry.** A lost answer cannot be told from a request that never arrived; the server does a named request once.

## Known limits

* Nothing the page holds is dropped for size: every text of a repository and every chunk of a feed stays until the viewer is destroyed (plan P2).
* The reader checks shapes, not meaning: a snapshot's text is read by the model, a layer item beyond `id` and `anchors` is not checked.
* Wire fields of `canvas-event-provider-1` are provisional until Fabric's transport ([VIEWER.md](../../VIEWER.md), "The provider").
