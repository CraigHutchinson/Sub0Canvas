# Follow-up session: shared command-line helpers

Backlog: item 7. Design: [AGENT_REVIEW.md](../../AGENT_REVIEW.md) section 7. Package 01 of [the agent review work](README.md).

## Goal
One copy of the command line's error and argument handling, usable in-process by a test, before a third command copies it again. No behaviour change.

## Left
Read first: `AGENTS.md` (code style); `app/sub0canvas.cpp` (`eprintln`, `fail`, the `snapshot` option parsing, the dispatch at the end); `app/history.cpp` (the second copy,
and `parse`); `app/browse.cpp`; the `sub0canvas_io` and `sub0canvas_app` targets in `CMakeLists.txt`.

* New `app/cli_util.{hpp,cpp}` in `sub0canvas_io`: `eprintln`; `struct CliError { int code; std::string message; }` (2 usage, 1 operational); an argument walker
  returning `std::expected`. Nothing in it calls `std::exit`.
* Port `sub0canvas.cpp` and `history.cpp`. `main` prints the error and returns the code. Every error that exits 2 today still exits 2, with the same text.
* Leave `browse`'s `{"ok":false,...}` output alone.

## Done means
`ctest --preset quick` and `npm test` pass; a new `test_cli_util` (label smoke) covers the walker and both codes; `eprintln` and `fail` have one definition.

## Environment and constraints
[AGENTS.md](../../../AGENTS.md). Out of scope: new commands, new exit codes for existing errors, replacing the process runner.
