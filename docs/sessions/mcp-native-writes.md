# Follow-up session: the MCP server's writes, symbols and claims in C++

Backlog N4. The owner's rule in [AGENTS.md](../../AGENTS.md): folding, edits and claims have one implementation, in C++.
`antigravity/bin/sub0canvas_mcp.py` has a second of each. Three seams, each landing whole (the Python copy is deleted in the change that replaces it), in
this order.

## Why it is not a small change

* The C++ edit command (`app/document_editor.cpp`) needs a git repository, an actor and the review log. The MCP server writes in any directory.
* C++ claims (`claims.hpp`) are events in a log. There is no command that takes or releases one, and no claim store for a directory that is not a repository.
* The MCP batch and script paths read their own staged bytes before publishing (`_BatchView`), so the executable must take proposed texts, not only files.

## 1. Symbols: one resolver

Python files are resolved with `ast` (`_find_python_symbol_span`, `_python_symbols`); every other language already asks `sub0canvas fold --request`.

* The Python outline provider sets `wholeLines`, with decorators and a shared closing line judged as the C++ and JavaScript providers judge them.
* The server resolves `.py` through the same structure request and derives the class headers, imports and enclosing symbol of a `grep` hit from its scopes.
* The syntax check before publishing uses the outline's `partial`, for every language that has a grammar, not only Python.
* Proven by: the MCP tests pass with `ast` no longer imported; a sandbox case for a decorated method and a comment on the closing line.

## 2. Edits: one writer

* `sub0canvas edit --root DIR --request -`: `{path, base, ops, text?}` where `base` is the content id read and `ops` are `planEdit`'s changes or a symbol
  target. It plans with the library (line ends, byte order mark and indentation in one place), and publishes by rename under one lock, with no log and no
  git. `text` gives a staged base for a dry run that returns the new text.
* `document_editor.cpp` calls the same publish function, so there is one atomic replace.
* The server's `_splice_lines`, `_recover_docstring`, `_write_locks` and `_publish_writes` go. Batch keeps only ordering.
* Proven by: the MCP edit tests; two processes writing one file, one refused with a stale base.

## 3. Claims: one store

* `sub0canvas claim take|release|list --root DIR`, over the library's claim reducers. The log is the repository's review log when there is one, and a
  scoped `FileLog` under `.sub0canvas-lock/` otherwise.
* A section claim is a claim of kind `block` (the resolved block id), so it follows a rename; `file#target` stays the spelling a caller gives.
* `claims.json`, `cursors.json` and their locks go. The last-put cursor becomes a note on the edit's event.
* Proven by: a claim taken through MCP refuses a `serve` session's edit of the same block, and the reverse.

## Owner decisions

* Whether a directory with no repository keeps claims at all, or claims require the review log. Provisional: keep them (agents run in scratch directories).
* The claim TTL (MCP: 60 s; the library's policy is data). Provisional: the server passes a policy naming 60 s.
