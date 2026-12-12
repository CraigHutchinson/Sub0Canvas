# Design: Unix-style CLI subset for the write-tooling proof of concept

Backlog item 25. This designs the Unix-style part of the
[write-tooling brief](write-tooling.md) section 4, for the brief's first proof of concept (section 1: draft and materialize,
directional writes, read near the last put). It is a design, not a build: nothing here is implemented, and every command form below is
**proposed**. Where Unix compatibility is claimed, it is claimed only for the documented subset, checked by the fixtures in section 9.
The terminal text is the product and JSON is the interchange form of the same typed operation
([DECISIONS.md](../DECISIONS.md#13-terminal-commands-and-interchange),
[DECISIONS.md](../DECISIONS.md#14-the-terminal-is-the-product)); the existing command line is documented in [CLI.md](../CLI.md), whose
conventions this subset follows unless a section below says otherwise and says why.

## 1. Scope: two steps, and what stays out

**Step 1, read-only, on a pinned snapshot:** paged `ls`, bounded literal `grep -n`, and `head -n` / `tail -n`. These inspect; they change
nothing, advance no cursor, and need no write authority. They are the read side an agent uses beside the brief's last-put reads: `ls` to
see what a snapshot holds, `grep` to find where a literal is written, `head`/`tail` to read a bounded window of one file exactly.

**Step 2, one write:** exact unified-diff `patch`, dry run and apply through the same transaction path as the brief's other writes
(sections 1 and 3). It is the only mutating command in the subset, and it lands after the read-only step so its refusal rules can be
proved against a snapshot the read commands already pin.

**Later, explicitly out of the proof of concept:** bounded `awk` field selection and `sed` substitution. The brief's constraints are
recorded here so the later design starts from them: an accepted grammar, escaping and supported options are recorded before either is
built; mutation routes through staged edits, never a direct write; no shell or general interpreter is invoked from a Canvas tool; the
reference set is the POSIX utilities index and documented platform differences. Also out: regular-expression `grep` (the subset is
literal), shell pipelines, redirection and glob expansion inside the tool (the caller's shell does those, as with `fold`'s quoted
wildcards), and any command not named above. An unknown command name is refused with the accepted list, never approximated.

## 2. Namespace: the options, and a recommendation

The brief's done-means requires the namespace decision recorded before expanding beyond the proof, so it is the owner's, taken here as a
recommendation with the alternatives kept visible. The existing line has both shapes: short top-level verbs (`fold`, `view`, `uses`)
and grouped commands (`review <command>`, `scope <command>`), and AUTHORING section 3 plans top-level `inbox`, `reply` and `state`.

| form | example | for | against |
|---|---|---|---|
| A. Top-level verbs | `sub0canvas grep -n TEXT PATH` | shortest; matches DECISIONS section 13 and planned `inbox`/`reply`/`state` | generic names overclaim compatibility; collide with future Canvas operations; no one place to gate the subset |
| B. Grouped | `sub0canvas unix grep -n TEXT PATH` | claim scoped by the name; one descriptor table and help page; precedent in `review`/`scope` | one word longer per call; a second grouping |
| C. Multicall (`argv[0]`) | `grep -n TEXT PATH` via links | exact Unix spelling | install/PATH surface, Windows first; hides that bounds and refusals are Canvas's |

**Recommendation: B, grouped as `sub0canvas unix <command>`.** The subset's value is that its bounds and refusals are Canvas's; the name
should say so. If use shows the extra word costs more than it saves, top-level aliases for the read-only four can be added later without
changing any typed operation — the reverse (retiring top-level names) is the expensive direction. The rest of this design writes the
grouped form; every form is proposed until the owner settles this.

## 3. Common conventions

These hold for every command in the subset; a command section below adds only what differs.

* **Pinned snapshot.** `--repo DIR` defaults to `.` and `--rev REV` to `HEAD`, as `coverage`, `declared` and `uses` already do
  ([CLI.md](../CLI.md)). Every answer names the revision it was taken at: in text as a first line only where section 5 says so, in
  JSON always. A revision that cannot be resolved is a usage error (exit 2), as elsewhere on the line. Whether the snapshot source
  also covers the canvas store — drafts and scratch blocks ([FOLDING.md](../FOLDING.md#16-scratch-blocks-and-creation-records-owner-2026-12-03))
  beside git revisions — is an open decision (section 10); step 1 is designed against the git-pinned source the read commands already
  share, and the typed operation takes a snapshot identity so a store source slots in without a new command shape.
* **Paths** are snapshot-relative, written with `/`, and resolved inside the snapshot root. Absolute paths, `..` escapes and aliases
  that resolve outside are refused whole and name the bound, never clipped — the edit-bound rule of
  [FOLDING.md](../FOLDING.md#15-hard-and-soft-blocks-where-an-edit-may-not-reach-owner-2026-12-03) section 15 applied to reads.
  The root itself is `.`.
* **Ordering is stable and locale-independent:** entries and matches sort by path in unsigned byte order, then by line number. The same
  snapshot and arguments always print the same bytes.
* **Bounds are explicit and never silent.** Every command has a line bound and a byte bound with stated defaults (section 5). Hitting
  one stops the output, prints a truncation line naming the bound and the flag that raises it, and sets `"truncated": true` in JSON.
  A bound is a cap, not a target: `--limit 0`, a negative or non-numeric value, or a value over the stated maximum is a usage error
  whose hint gives the default and the maximum.
* **Paging** is by cursor, as `review inbox` already pages: `ls` takes `--limit N` and `--after PATH` (the last path of the previous
  page; the next page starts after it in the stable order). A cursor that is not in the snapshot is refused, not restarted from the
  top. `grep`, `head` and `tail` are bounded windows rather than pages; their bounds say how to see more.
* **`--` ends the options**, as everywhere on the line: everything after it is an operand, even if it starts with `-`. An unknown
  option, a missing value, or a repeated single-use flag is a usage error whose hint lists the accepted flags for that command.
* **Defaults are stated, never guessed.** Each flag's default is in its command's table and in the generated help (section 6); an
  omitted value takes the stated default, and the JSON answer echoes the effective bounds so a caller can see what was applied.
* **Text is exact.** File bytes are printed as they stand, line endings included; a final line without a newline is printed without
  one and marked in JSON (`"finalNewline": false`). Nothing is normalised, wrapped or recoloured, and no colour or column layout is
  emitted when stdout is not a terminal — the subset never emits either, so piped and terminal output are the same bytes.
* **Binary files** (a NUL byte in the first block read, the usual test) are not printed by `head`/`tail` and not matched line-wise by
  `grep`: the command names the file as binary and moves on (`grep`) or refuses it (`head`/`tail`, exit 1). `ls --long` reports the
  kind. The exact binary test is recorded with the fixtures, not left to each implementation.

## 4. Exit codes

The house codes hold ([CLI.md](../CLI.md)): **0** the command ran, **2** it could not be understood, **1** it was understood and could
not be done. `grep` is the one documented exception, as `review` and `snapshot`/`history` already are: where compatibility is claimed,
its match / no-match / error statuses are the Unix ones, because scripts and agents branch on them.

| command | 0 | 1 | 2 |
|---|---|---|---|
| `unix ls` | listed (an empty directory is 0, with no entries) | a path is not in the snapshot, or is not a directory where one is required | usage: bad flag, bad bound, unresolvable revision |
| `unix grep` | at least one match printed | no match in the searched snapshot | error: usage, unresolvable revision, or a path that cannot be searched |
| `unix head` / `unix tail` | printed | a path is not in the snapshot, is a directory, or is binary | usage |
| `unix patch` | dry run clean, or applied | refused: mismatched context or revision, unsupported form or path, already applied | usage, or a diff that does not parse as the accepted subset |

The `grep` exception is a decision for the owner (section 10): the alternative is house codes throughout, which makes no-match and
operational failure the same status and breaks the compatibility the fixtures would otherwise check. Errors print
`sub0canvas: <message>` on stderr, with the repair hint of section 6 where one applies; a no-match `grep` prints nothing on either
stream, as Unix does.

## 5. The commands

Forms are proposed. Flags not listed are not accepted; listing a Unix flag as accepted-but-ignored (such as `grep -n`) is a deliberate
compatibility choice, recorded per flag, and anything else refuses by name.

### `unix ls` — what a snapshot directory holds, paged

```
sub0canvas unix ls [--repo DIR] [--rev REV] [--limit N] [--after PATH] [--long] [--json] [--] [PATH]
```

PATH defaults to `.` (the snapshot root) and must be a directory in the snapshot. One entry per line, name only, directories suffixed
`/`, in the stable order of section 3 — never columns, so the output is the same in a pipe, a file and a terminal. Dotfiles are
entries like any other: the snapshot has no hidden-file concept, so there is no `-a`; `-a` refuses with that reason in its hint.

| flag | meaning |
|---|---|
| `--limit N` | Entries per page. Proposed default 100, maximum 1000. |
| `--after PATH` | Page cursor: start after this entry path. Default: from the first entry. |
| `--long` | One line per entry as `kind  bytes  lines  path`, kind one of `file`, `dir`, `binary`, `link`; lines is `-` for a directory or binary file. |
| `--json` | snapshot envelope (section 5, `grep`), `path`, `entries` of `{path,kind,bytes,lines}`, `truncated`, `next` cursor or null |

Recursion is not in step 1: a caller pages directory by directory, or searches with `grep`. A `-R` that walks a subtree under the same
page bound is a later addition if use asks for it, recorded as such rather than half-specified now.

### `unix grep` — bounded literal search, with line numbers

```
sub0canvas unix grep [--repo DIR] [--rev REV] [--max-matches N] [--max-bytes N] [--json] [-e] [--] PATTERN [PATH...]
```

PATTERN is a literal byte string, matched case-sensitively within one line; it is never a regular expression, and a pattern containing a
newline is a usage error. `-e` before the pattern is accepted so a pattern starting with `-` needs no `--` dance, though `--` works as
everywhere. PATH operands default to `.`; a directory operand searches every text file under it in the snapshot, in stable order; a file
operand searches that file. Ignored and untracked files are not in a git-pinned snapshot and so are not searched; that is a property of
the source, stated in the help, not a flag.

Output is `path:line:text` per match, line numbers always on: `-n` and `-F` are accepted and change nothing, because line-numbered
literal search is the only form the subset has. The matching line is printed whole unless the byte bound cuts it, in which case the cut
is marked on the line and in JSON; a match is never reported without its line. Context flags (`-A`, `-B`, `-C`), `-i`, `-v`, `-c` and
`-l` are not in the subset and refuse by name with the accepted list.

| flag | meaning |
|---|---|
| `--max-matches N` | Matches printed before truncation. Proposed default 200, maximum 10000. |
| `--max-bytes N` | Output bytes before truncation. Proposed default 262144 (256 KiB), maximum 1048576 (the `fold` budget cap). |
| `--json` | `{"snapshot":{"repo":DIR,"rev":REV},"pattern":...,"matches":[{"path","line","text"}],"files":N,"binarySkipped":[...],"truncated":bool}` |

Exit status is section 4's table: 0 match, 1 no match, 2 error. A search cut by a bound still exits 0 if a match was printed; the
truncation line and `"truncated": true` say the answer is partial, so a caller never mistakes a bounded search for a complete one.

### `unix head` / `unix tail` — a bounded window of one file

```
sub0canvas unix head [--repo DIR] [--rev REV] [-n N | --lines N] [--max-bytes N] [--json] [--] PATH...
sub0canvas unix tail [--repo DIR] [--rev REV] [-n N | --lines N] [--max-bytes N] [--json] [--] PATH...
```

`-n N` and `--lines N` are the same flag; proposed default 10, as Unix, maximum 10000. `head` prints the first N lines, `tail` the last
N, bytes exact (section 3). With more than one PATH, each file's window is preceded by `==> PATH <==` and a blank line, as Unix does;
with one, no header. A file shorter than N prints whole and exits 0. `--max-bytes` (proposed default 262144, maximum 1048576) bounds
the printed bytes across all operands; a window cut by it is marked, never silently shortened, and the JSON form reports per file
`{"path":...,"firstLine":N,"lastLine":N,"lines":N,"bytes":N,"finalNewline":bool,"truncated":bool}` inside the usual snapshot envelope.
`tail -f` and byte-count forms (`-c`) are not in the subset and refuse by name: following a pinned snapshot is meaningless, and a byte
window is the brief's last-put read, which already has that shape.

### `unix patch` — exact unified diff, dry run and apply (step 2)

```
sub0canvas unix patch [--repo DIR] [--rev REV] [--dry-run | --apply] [--strip N] [--json] [--] [DIFF]
```

The diff is read from DIFF, or from standard input when DIFF is omitted or `-`. The accepted subset is exact unified diff and nothing
else: `---`/`+++` header pairs, `@@ -a,b +c,d @@` hunks, context, `-` and `+` lines, and `\ No newline at end of file`. Refused whole,
with the bound or form named: fuzz and offset search (a hunk applies at its stated lines against the pinned revision or not at all),
context that does not match byte for byte including line endings, binary diffs, mode changes, renames and copies, timestamps or
function-context text being load-bearing (they are ignored only where the grammar says so), and any path that escapes the snapshot root.
Create (`--- /dev/null`) and replace are in the subset; delete (`+++ /dev/null`) is refused in the proof of concept and recorded as
later, because deletion has no create-if-absent counterpart in the brief's first slice.

`--strip N` (proposed default 0, maximum 8) removes N leading path components from both headers before containment is checked, so a
git-style `a/`/`b/` diff is applied with `--strip 1` explicitly rather than by guessing. Whether the common `a/`/`b/` pair should be
recognised without the flag is an open decision (section 10); exactness argues no.

Dry run validates every hunk against the pinned revision and prints one line per file — `would create PATH`, `would modify PATH
(+A -D)`, or the refusal — changing nothing. Apply runs the same validation, then publishes through the brief's transaction path:
all files or none, per-file revisions revalidated at publication, create through the create-if-absent materialization of brief section 1
so an existing file, empty or not, is never overwritten by a create. A patch spanning several files is several edits in one transaction,
one per file: no hunk, and no edit, crosses a file bound
([FOLDING.md](../FOLDING.md#15-hard-and-soft-blocks-where-an-edit-may-not-reach-owner-2026-12-03) section 15). The receipt names the
operation ID, each file, its resulting revision and content hash, and advances the last-put cursor as brief section 1 specifies;
replaying the same operation ID returns the original receipt, and re-applying the same diff under a new ID refuses as already applied,
bytes unchanged. Which of dry run and apply is the default when neither flag is given is an open decision (section 10): Unix applies,
an agent-facing write tool argues for dry run first; the design takes no silent side.

## 6. Typed operations, descriptors and repair hints

Each command is one typed operation in the backbone, with the CLI, the SDK and tool calls as three spellings of it (brief section 4;
DECISIONS section 13). Proposed operation names, to settle with the namespace: `unix.ls`, `unix.grep`, `unix.head`, `unix.tail`,
`unix.patch`. The JSON request form carries the same fields the flags set; the `--json` answer shapes of section 5 are the operation's
result, not a CLI-only rendering.

One descriptor per operation is the single source for: the CLI flags and their defaults and maxima, the generated `--help` text, the
tool capability description an agent harness reads, and the request validation. From the brief, as requirements on that descriptor:

* **Explicit enums and strict defaults.** A field with a closed set of values declares the set; an omitted field takes the stated
  default, and the effective value is echoed in the result. There is no field whose omission means "guess".
* **Reject before staging.** Null, empty, unknown or conflicting fields refuse before anything is staged or written, where the field
  does not admit them — `--dry-run` with `--apply`, a bound over its maximum, a pattern with a newline, a cursor outside the snapshot.
  A refusal changes no bytes, advances no cursor and records no receipt.
* **Repair hints.** A refusal that a caller can fix carries one specific hint: the valid choices, or the default and limit, in bounded
  length. The hint is part of the typed result (`error.code`, `error.field`, `error.message`, as `review` already answers), so CLI,
  SDK and tool callers repair the same way.
* **Parity and stale builds.** CLI help, SDK surface and tool descriptions are generated from the descriptors, and a fixture checks
  that a stale build's help is detected rather than trusted (section 9): the descriptor set carries a version the help prints, and the
  parity check compares the three spellings field by field.

The command gate of [AUTHORING.md](../AUTHORING.md) section 3 classes commands as `answer`, `steer` or `spend`. The read-only four are
`answer`. `unix patch --apply` changes what the document holds and is `steer` in that vocabulary; whether a direct CLI invocation
takes the gate's confirmation, or the explicit `--apply` flag is the confirmation, is an open decision (section 10) — the design does
not route around the gate by silence.

## 7. Safety and refusal rules, together

* Read-only first: step 1 cannot write, and its commands take no write authority, no actor and no operation ID.
* Every refusal is whole: no partial page, partial match list presented as complete, or partial patch. Bounds truncate output only
  where section 3 says so, and always marked.
* Paths are contained (section 3); edits are bounded per file (FOLDING section 15); a writer bound inside a virtual block keeps that
  bound, as the brief's ownership rules already state.
* `patch` refuses fuzz, unsupported forms and paths, and mismatched context or revisions (brief section 4), and a create never
  overwrites. Bytes are unchanged on every refusal, checked by fixture, not by intention.
* Nothing invokes a shell or a general interpreter, in the subset or in the later `awk`/`sed` evaluation.
* Deterministic output: stable ordering, no locale, no colour, no timestamps in answers. The same snapshot and request give the same
  bytes on every platform, which is what makes the fixtures portable.

## 8. Composition with the brief's first proof of concept

This subset does not redesign brief section 1; it composes with it. Draft and materialize stay the write path for a new file, and
`unix patch` create is one caller of that materialization, not a second one. Directional writes (`append_front` and its siblings, or
`append_at`) stay the insertion primitives; `patch` is for a caller who already holds a diff, and the two meet at the transaction path
and the receipt. Read near the last put stays the cursor read; `head`/`tail`/`grep` are snapshot reads for a caller who has a path or a
literal rather than a cursor, and an applied patch advances the cursor so the two compose in one session. Ordered batches (brief
section 3) can later take these operations as steps — `grep` as the exact search a later `replace` binds to — but no batch form is
designed here. The editor-tool receiving proof is unchanged; these commands give that agent its inspection step (`ls`, `grep`,
`head`) in the same vocabulary a person would use in a terminal.

## 9. Fixtures and acceptance

Fixtures are generated in this repository, deterministic, and checked byte-identical, per the standing rules; each names its origin and
checking test when it lands. The list the brief names, made concrete:

* **`grep` compatibility:** match, no-match and error fixtures asserting stdout, stderr and exit status together for the documented
  subset — including a pattern starting with `-` (via `-e` and via `--`), a directory operand, a binary file skipped and named, a
  bound-truncated search, and an unknown flag refusing with the accepted list.
* **`ls` paging:** a directory larger than one page, paged by cursor to exhaustion with no entry repeated or skipped; an empty
  directory; a cursor outside the snapshot refusing; `--long` kinds including binary and link.
* **`head`/`tail`:** fewer lines than asked, exactly N, a missing final newline, CRLF bytes preserved, multiple operands with headers,
  a binary operand refused, `-n 0` printing nothing and exiting 0.
* **`patch`:** create and replace; multiple hunks in one file and across files in one transaction; line-ending differences refused
  (a CRLF diff against an LF file and the reverse); repeat application refused with bytes unchanged; a hunk at wrong lines refused
  with no offset search; an escaping path refused; a create over an existing empty file refused; dry run changing nothing; a failing
  last file leaving every file untouched.
* **Descriptors:** CLI, SDK and tool parity field by field; stale-build help detected by descriptor version; repair hints bounded and
  naming the valid choices or the default and limit; null, empty, unknown and conflicting fields refused before staging; bytes
  unchanged on every refusal above.

**Done means, for this design:** an implementation session can build step 1, then step 2, from this document and the brief without
further design decisions except the owner's in section 10; the command forms, defaults, bounds, output shapes and exit codes it must
match are stated here and move into [CLI.md](../CLI.md) as each command lands, CLI.md remaining the one home for the built line. This
document is then retired into the brief's history, per the docs rule: git keeps it.

## 10. Open decisions for the owner

1. **Namespace** (section 2): grouped `sub0canvas unix <command>` (recommended), top-level verbs, or another grouping. Gates the
   operation names and the help shape.
2. **`grep` exit codes** (section 4): Unix match / no-match / error as a documented exception (recommended), or house codes
   throughout.
3. **Snapshot source** (section 3): git-pinned only for step 1 (recommended), or wait until drafts and scratch blocks are listable
   through the same commands. Gates whether `ls` can show a draft before materialization.
4. **`patch` default** (section 5): dry run unless `--apply` (safer for agents), or apply unless `--dry-run` (Unix). 
5. **`patch --strip`:** explicit flag only (recommended), or recognise a leading `a/`/`b/` pair automatically.
6. **Gate confirmation for `patch --apply`** (section 6): the command gate's confirmation, or the explicit flag as confirmation.
7. **Proposed bound values** (section 5): page 100, matches 200, output 256 KiB, lines 10 — defaults to tune by use, recorded here
   so tuning is a change to stated numbers, not to behaviour nobody wrote down.
