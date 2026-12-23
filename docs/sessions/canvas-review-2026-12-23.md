# Canvas end-to-end review, 2026-12-23: findings ledger

Every finding, its severity, what happened to it and the case weighed both ways before acting (owner: the existing behaviour may be wrong, or right and the
finding wrong). Commits are on the branch this file arrived with; planned items live in [BACKLOG.md](../BACKLOG.md#next-phase). Delete this file once the
branch is merged and its open rows are in the backlog only.

Severity: **high** = wrong or lost data, or a view an agent cannot trust; **medium** = misleading, a crash on unusual input, or cost that grows badly;
**low** = tidiness.

## Fixed

| # | sev. | finding (verified in code; a test fails without the fix unless said) | for | against | taken |
|---|---|---|---|---|---|
| 1 | medium | A budget floor re-rendered, re-read and re-parsed the whole view for every file and level: about F squared renders for F files | the cost grows with project size, and each probe over git starts reads | a second costing path can drift from the renderer | each file measured once per level, texts read once; the final view is still rendered whole. Checked against a full render on every probe (temporary assert) |
| 2 | high | A line over 1,000 bytes was cut part-way in a view | the owner's rule for this review: omit whole units, never cut | **reverses FOLDING 14.4 choice 7** ("clipped at 1,000"): a cut line showed its start, which names a long declaration | left out as a one-line fold naming its size and the READ that returns it whole. Owner may prefer the old choice |
| 3 | high | A SEARCH edit wrote LF lines into a CRLF file | mixed line ends in the user's file; line edits already kept CRLF | a model that meant LF is overridden, but a reply cannot express that anyway | the replaced lines' ending is kept |
| 4 | high | A line or symbol edit dropped the code fences written into a Markdown file | silent loss of content | models do wrap replies in fences | code files unchanged; in Markdown only a pair naming `markdown`/`md` is taken as wrapping |
| 5 | high | A line edit at the top of a file with a byte order mark lost it, or left it mid-file on an insert before line 1; views printed it | encoding marker corrupted by an unrelated edit | a line operation can no longer remove the mark (a whole-file replacement can); an event log recorded earlier in which a line edit removed it no longer replays | kept first, not printed. The log case needs someone to have deleted the invisible mark in a line edit; new records are checked by trial before they are written |
| 6 | medium | Delta `brief` cut names at a byte: invalid UTF-8 possible, two keys could collide | broken JSON | `brief` is size bounded; whole names could grow it | long kind and actor names are counted, not listed; overlap paths whole (their number is bounded) |
| 7 | medium | Fold labels cut names and include paths mid-word (48 and 240 bytes) | a cut name cannot be asked for | longer rows | names whole, items listed whole and the rest counted. Prose excerpts (docstring, first line) stay excerpts: rejected, they are quotations, not addresses |
| 8 | low | Error messages quoted text cut mid-character | invalid UTF-8 in messages sent on as JSON | none | quoted on a character boundary, marked |
| 9 | medium | An isolated MCP view stopped mid-section at its budget | partial code invites a wrong edit | at a tiny budget nothing is shown where one row was | a section is whole or folded |
| 10 | medium | MCP lock names passed the 255-byte file name limit for deep paths, so those files could not be edited | real trees reach it | a digest name is unreadable | digest only past 200 bytes |
| 11 | medium | `renewClaim` dereferenced null when the given policy lacked the claim's mode | crash from a caller's data | callers normally pass one policy | returns an error |
| 12 | medium | `FileSystemSource::list` listed a nested `.git`, so a folder of clones folded their object stores | noise and cost, binary files | someone might want to browse `.git`; no view operation needs it | skipped |
| 13 | medium | The budget line of a project fold printed after the first file (recorded in the sandbox list) | it speaks of the whole view | expected text changes | last row |
| 14 | medium | A project view of names alone could pass its maximum in silence, though FOLDING 4.5 says it says so | verified: no file text, so no reduction and no notice | none | said |
| 15 | medium | No library source over a live canvas (a test double only), which a consumer's view of its own work needs | the end state reads the canvas | more public surface | `CanvasSource`, tip or pinned; the test double renamed `SteppedCanvasSource` |
| 16 | medium | FEATURES and FOLDING mixed built and planned, with stale claims (viewer "read-only", query "no transport", presence "planned", header rows "not charged") | each checked in code | | split into current, planned and end state |
| 17 | low | BACKLOG held done items and several lists of open work | | condensing can lose detail | one next-phase list; numbered items kept |

## Planned

| # | sev. | finding | why not now | where |
|---|---|---|---|---|
| 18 | high | The MCP server splices files, resolves symbols and keeps claims in Python beside the C++ canvas, against DECISIONS section 13; its claims and the library's do not see each other | a rewrite of the server's write path needs command surface first | N4 |
| 19 | medium | The maximum is not hard: overlay rows and per-file-batch notices are outside it; no consumer cost function | needs one search over files, folders and overlays | N1 |
| 20 | medium | Distance from focus is the caller's to compute; `floor` and `nearest` are not on the CLI or MCP | design of the focus input | N2, N7 |
| 21 | medium | Fold levels are not kept in a view record | format change | N3 |
| 22 | low | Three string views (`foldedViewFor`, `sectionViewFor`, `regionView`) duplicate the planner; `foldedViewFor` estimates 60 bytes a fold | the consumer calls two of them: removing now breaks it | N5 |
| 23 | low | Sandbox answers known wrong (wrapped import tail, scope-closing lines, `= default` destructor) | outliner work | N8 |

## Rejected, with the reason

| finding | reason |
|---|---|
| `Canvas::addFile` over an existing path inside a `CanvasTrial` is not rewound | it is documented to reset the path's history; no caller does it inside a trial, and a guard would cost every mark |
| `answerRead` stops at 160 lines | whole lines, and the header states the range shown, so the reader can ask on |
| `canvas_grep` stops at `maxMatches`; a project view reads at most 512 files; a folder lists 64 closed subfolders | whole units, each says what it left |
| `canvas_zoom` folds twice to tell whether a target matched | bounded by one file's fold; the alternative is parsing rendered text |
| The Web editor's check-then-rename can still lose a write made between them | the smallest window a portable rename leaves; a journal records the intent |
| Predictable `serve` session ids | reachable only over its own stdio or behind the bridge's per-run token |
| Local HTTP surface (host, origin, token, static files, argument passing) | reviewed, nothing to change |
| `renewClaim`-like null uses in the claim reducers | the reducers use the one registered policy, which validated the mode at take |

## Second pass, no finding

View-definition evaluation (depth, node and interval bounds, path checks), the browse queries, the live-text index, hunk parsing, the git-ref log's
compare-and-swap append and the view catalog's host: inputs are bounded and refused whole.

## Not reviewed

Read lightly or not at all: the outline providers and Tree-sitter engine; block index, hunks and body store; store reducers, inbox, link policy and audit;
resolver and anchors; view catalog planning; the core `query-1` layer; revision index, block tables and the native protocol; event provider, scope
archive and browse session; the Web viewer's scripts (checked only for markup injection); the desktop, Python and VS Code viewers; benchmarks, tools and CMake
beyond the module list. No timing run, sanitizer build, Windows build or browser check was made. These are N9.
