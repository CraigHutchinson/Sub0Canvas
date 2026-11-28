# Local Git source and outline delivery

The loopback viewer can now request a live outline from a named local Git repository. Both formats use the same `GitSource` and
`RevisionIndex`. The JSON arm uses the same block projection as query and snapshot. The binary arm uses the native protocol.

```text
/outline?repo=self&paths=app,lib/src&rev=<commit>&history=10&format=json
/outline?repo=self&paths=app,lib/src&rev=<commit>&history=10&format=native
```

The endpoint looks up repositories through the existing named allowlist. It requires relative, non-root paths, bounds the history window to
200 commits and caps responses at 64 MiB. It reports producer time with `Server-Timing`. The viewer can pass either URL as its `frame`
parameter and choose `decoder=json`, `decoder=js` or `decoder=wasm`. The Node test checks full parity at a pinned revision, including
signatures, revision metadata and scope. The Git source test checks raw blob bytes, non-document objects and unavailable revisions.

```sh
GECKODRIVER=/path/to/geckodriver FIREFOX=/path/to/firefox node wasm/browser.mjs --git
```

## First live baseline

The loopback run pinned Sub0Canvas at `147851e`, scoped to `app` and `lib/src`, and replayed 10 commits. It produced 643 blocks from 60 file
reads. Git ran two revision probes, one scoped log, four diffs, one tree listing and two blob batches. Firefox 161 recorded 21 fresh navigations
per format.

| Decoder | Response bytes | Git producer p50 | First paint p50 / p95 |
|---|---:|---:|---:|
| JSON | 120,731 | 45.62 ms | 62 / 70 ms |
| JavaScript binary | 91,199 | 45.73 ms | 62 / 74 ms |
| Wasm | 91,199 | 45.63 ms | 63 / 71 ms |

This scope makes Git production the main measured cost. Keep the viewer default decision open for larger repositories, real HTTP compression,
and an adapter comparison that can distinguish Git walking, object reads, and replay.

## libgit2 evaluation

Start with local object access behind the existing `DocumentSource::read` contract. A libgit2 reader would retain a repository handle,
resolve the requested paths through commit trees and read blob bytes in process. Preserve exact file bytes and input order, distinguish known
non-documents or absent paths from unavailable objects, and never fetch missing objects. Cache immutable object IDs within a bounded budget.
Resolve movable revision names at request boundaries. [libgit2 repository opening](https://libgit2.org/docs/reference/main/repository/git_repository_open_ext.html)

Keep the current Git CLI as the history baseline. Today it delegates first-parent scoped history to git, which can use the commit graph and
changed-path Bloom filters. Replacing that with a commit walk can increase work even when each object lookup becomes cheaper. Treat tree
diff and rename detection as a separate comparison. libgit2 exposes a rename/copy pass with its own similarity implementation and limits.
[libgit2 rename and copy options](https://libgit2.org/docs/reference/main/diff/git_diff_find_options.html)

Compare direct libgit2 reads, current batched CLI reads and a persistent `git cat-file` control against the same pinned fixtures. Exercise
bare and worktree repositories, moving refs, shallow and partial history, rename/copy behavior, and both loose and packed objects. Establish
which repository object formats the candidate supports before enabling it. Require matching block identities and payloads on supported repositories.
Use Sub0Perf for native measurements and report subprocess counts, bytes, cold and warm timings, and memory. Use the live Firefox benchmark to
check whether an adapter gain reaches first paint. The libgit2 development SDK is unavailable in the current environment.
