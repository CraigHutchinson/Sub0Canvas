# Plan: the provider seam

Open work only. Each item names the test to see failing first.

| # | item | test to see failing first | needs |
|---|---|---|---|
| P1 | Offer removing a refused source at once, as a host's choice (`mount` option); the default keeps it and marks it (S12) | `test/view-shell.test.js`: with the option, a 403 after a shown cut leaves no source text | a consumer that needs it |
| P2 | Bound what the page keeps: repository texts and feed chunks | `test/provider.test.js`: a long feed holds at most the limit and marks the omission | a stated limit |
| P6 | Give the source's `fold` a root: the call names a root path and levels, the source answers from its folder listing (rows for closed folders, no file bodies) and reads only the files shown above their name line; the page stops sending texts it already read (the viewer's root proof of concept sends the listed files, with texts of those read, through the same `fold` call) | `test/provider.test.js`: a root fold of a 1,000-file folder reads only the open files' bodies | the library's root fold ([FOLDING.md](../../FOLDING.md) 11.2a) |
| P5 | Report an edit as unknown, not refused, when its session went before the retry | `test/commands.test.js`: a lost answer, then a closed session | what the server can say of a request made in another session |
