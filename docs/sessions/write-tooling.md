# Follow-up session: safe writes through the Canvas CLI and tools

Backlog item 25. Reviewed by Astra on 2026-12-04. The scratch-file lifecycle extends [FOLDING.md §16](../FOLDING.md#16-scratch-blocks-and-creation-records-owner-2026-12-03).
File and block ownership follows [FOLDING.md §15](../FOLDING.md#15-hard-and-soft-blocks-where-an-edit-may-not-reach-owner-2026-12-03). Terminal, SDK and tool calls share the same typed operations, with JSON as interchange.
See [DECISIONS.md §13](../DECISIONS.md#13-terminal-commands-and-interchange).

## Gaps in the existing path

- The [MCP adapter](../../antigravity/README.md) provides staged single-worktree-file edits, append, `read_near`, `ls`, `grep` and ordered batches. These are adapter operations; the native shared write and durable multi-file publication contracts below remain open.
- `applyReply` already works on a copy for atomic in-memory replies. It groups work by operation type around a shared base revision. An ordered transaction needs
  per-file revisions, typed results of earlier steps and one publication of changes, receipts and cursors. Squad's Canvas executor opts into partial replies for its
  current loop. Adoption must be deliberate so a batch request cannot silently enter that partial path.
- The current continuation seam helper repairs cut-off model replies, including layout repair and an eight-byte match threshold. Persistent edits need their own
  byte-exact seam contract. Share only exact matching primitives that pass both sets of tests.
- Scratch blocks already have a planned creation record with who, what and why. The missing pieces are first-class draft file identity, create-if-absent materialization,
  retry and a receipt the client can verify. A proposed path is a hint until materialization is authorized against the current project state.

## 1. First proof of concept

**Draft and materialize a new file.** Use a stable scratch ID and revision. Write and preview the draft through the existing file and block surfaces. Publish a ready draft
by naming an explicit repository or workspace and destination. Inside the final transaction, verify the draft revision, target absence, path containment and write authority.
Record the source revision, destination and resulting text ID once. Publish through the I/O adapter without overwriting any existing file, including an empty one.
Replaying the same operation ID returns the original receipt. It must distinguish a genuine retry from a new request with different bytes or destination.
Test two writers choosing the same path, a changed draft, an existing empty target, escaping paths or aliases, and interruption before and after publication.

**Directional writes.** Start with one insertion primitive for file or block front and back, and before or after a resolved sibling or anchor. Treat names such as
`append_front`, `append_back`, `append_before` and `append_after` as proposed command forms. Compare them in a local-model A/B against a single `append_at` with a
closed position enum. Use identical targets and engines, counterbalanced ordering and seeds, and score exact file bytes, wrong side or wrong target, refusals, retries
and tokens. Keep numeric offsets for explicitly addressed edits. Named boundaries must resolve against a pinned revision and respect hard edit bounds.

For line joins, default `ensure_newline` to true. If both sides have bytes and neither supplies the boundary newline, insert one using the file's EOL convention
or the declared new-file default. Preserve existing separators, including intentional blank lines. Define the mixed-EOL fallback as policy and keep empty writes
as no-ops. Offer raw joining explicitly for callers requiring exact concatenation. Test LF, CRLF, mixed EOL, missing final newline, empty files and adjacent folds.

**Read near the last put.** Track the last successful write receipt per actor or session and file. It carries operation ID, revision, content hash, byte offset and
derived line number. Use zero-based half-open byte bounds for new bytes and one-based display lines. `read` with `anchor=last_put` accepts a bounded
line window relative to the anchor or one explicit byte window. The provisional line bounds are `before_lines=-10` and `after_lines=10`, inclusive
of the anchor and clamped to the file. Require nonpositive before and nonnegative after offsets. Reject conflicting window modes. Edits, append
and materialization advance the cursor after commit. Refusals, no-ops and staged proposals leave it where it was. Use revision lineage to rebase an unrelated
change when unambiguous. Report `stale_cursor` on an overlapping edit, deletion or ambiguous same-boundary insertion. Verify independent sessions, replayed
operation IDs and cursor state after rollback.

## 2. Guarded continuation

- `append_continue` pins a target revision and boundary. Search from the longest exact suffix ending there against the corresponding prefix of the incoming bytes.
  Never move the seam to an interior match. Treat a match repeated at another plausible boundary in the bounded tail as ambiguous. A scan that cannot establish
  confidence within its budget yields an ambiguous result.
- Compare the proposed floor of 16 bytes or two meaningful non-whitespace tokens on labeled held-out cuts. Token counting must use a declared lexical rule.
  Punctuation-only, whitespace-only and boilerplate matches cannot auto-write merely because they clear a byte count. Compare stricter policies if false trims
  persist. Explicit raw append covers intended concatenation. Fixtures include repeated braces and identifiers, indentation, mid-token cuts, UTF-8,
  CRLF, intentional repetition and a very large file with a short usable tail.
- A uniquely supported seam writes only the delta and returns `status=aligned`, `seam_byte`, `seam_line` and `overlap_bytes`. For a weak or ambiguous seam,
  return `status=ambiguous_seam` with bounded `candidates` and a tail window. Show `context_before | context_after` within about 120 characters when the
  join would be unclear, without splitting a UTF-8 character. Refuse the write by default. Explicit staging and confirmation bind the candidate, revision, payload
  and operation ID. Confirm rechecks authority and content before publishing and is safe to retry.
- Gate false trims separately from correct reconstruction and refusals. Require zero wrong writes on the acceptance corpus and report bytes inspected, p95
  latency and the cost of refused seam hints. Acceptance includes a concurrent change between stage and confirm.

## 3. Ordered and atomic batches

Run `find`, `replace`, `append` and later `materialize` against staged in-memory buffers in declared order. A later step can use a typed earlier result such as
`@match_end` or `@target_file`. Bind only prior steps. Ranges carry a file and the staged revision that produced them. Reject unknown, stale, cross-file or
overlapped references. Default to one match for a replacement and require an explicit mode for multiple matches. Distinguish literal search from regex.
[Approximate discovery](../BACKLOG.md#approximate-block-and-text-discovery) can suggest a candidate for a later exact search. Batched edit references need a verified range.

Revalidate the complete read and write sets at publication, including observed absent destinations. If any operation or precondition fails, leave all files,
cursors and receipts untouched. Prove single-file disk publication and multi-file Canvas publication first. Durable atomic multi-file publication needs a
transactional store or immutable blobs and one snapshot/head switch with readers pinned to one generation. Independent file renames can expose a partial result.
Keep raw-worktree multi-file writes staged until a durable publication and recovery contract is proved. Test zero and ambiguous matches, failing last step,
mid-commit crash/recovery, stale one-of-two files, duplicate requests and concurrent readers that must see a complete old or new generation.
For the distinction between transaction success and what concurrent readers can observe, see [Git update-ref](https://git-scm.com/docs/git-update-ref.html).

## 4. Unix-style coverage and tool discovery

The initial subset is designed in [write-tooling-unix-cli-design.md](write-tooling-unix-cli-design.md): scope, namespace options,
command forms, exit codes, typed-operation mapping, refusal rules, fixtures and the owner's open decisions.

- Start with paged `ls`, bounded literal `grep -n` and `head -n`/`tail -n` on a pinned snapshot. Specify stable ordering, line and byte bounds, and `--` handling.
  Where CLI compatibility is claimed, check output and exit status against fixtures for the documented subset, including grep match, no match and error.
- Add exact unified-diff `patch` with dry run and apply through the same transaction path. Refuse fuzz, unsupported forms and paths, and mismatched context
  or revisions. Seed fixtures with create and replace, multiple hunks, line-ending differences and repeat application.
- Later evaluate a bounded `awk` field-selection and `sed` substitution subset. Record the accepted grammar, escaping and supported options. Route mutation
  through staged edits. Do not invoke a shell or general interpreter from a Canvas tool. The reference set is the POSIX utilities index and documented platform
  differences. [POSIX Shell and Utilities](https://standards.ieee.org/ieee/9945/12489/).
- Generate CLI help and tool capability descriptions from the same descriptors. Use explicit enums and strict defaults for omitted values. Reject null, empty,
  unknown or conflicting fields before staging when the field does not admit them. Include a specific runtime repair hint with valid choices and the default or
  limit. Check CLI, SDK and tool parity, stale-build help, bounded hints and bytes unchanged on refusal.

## Editor-tool receiving proof

Open an empty workspace and have a configured agent draft and materialize a self-contained HTML page through Canvas operations. Reread it with the
bounded folding tool. Capture the complete tool trace so it shows which Canvas write and read operations ran. Prove the page script and required
interactions in a smoke run before the full suite. Use explicit ranges for the sample HTML until semantic HTML outlining is available.

## Done means

The first proof of concept drafts, writes, inspects and materializes one file from both CLI and SDK on the same typed operations. Later work is accepted by the
seam and batch fixtures above and deterministic Sub0Perf gates for seek/scan volume, receipt sizes and publication work. Record the namespace/ownership and
durable backend decisions before expanding beyond the proof. Use a Squad fixture with no hosted model for the receiving checks, and keep the directional
model A/B separate from deterministic correctness.
