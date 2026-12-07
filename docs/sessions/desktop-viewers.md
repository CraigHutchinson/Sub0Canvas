# Follow-up session: native and Python desktop viewers

Backlog: [Desktop viewers](../BACKLOG.md#desktop-viewers). Design: [Git replay and frontends](../BACKBONE.md#git-replay-and-frontends) and [Web V1a](../AUTHORING.md#7-slices).

## Goal

Give people a read-only desktop viewer for a local Git revision and give Python users a reusable API for scripts, notebooks and viewer extensions. The Web front end is the Canvas shell (`index.html`), which takes over the lazy Git browse workflow from the `git-browser.html` spike ([one viewer](viewer-consolidation.md)). Develop the desktop viewers alongside Web V1a, using the same C++ browse and language-provider code.

## Left

Both viewers build on the [shared C++ browse session](../GIT_SOURCE.md#pinned-browse-sessions).

The [native Qt viewer](../GIT_SOURCE.md#native-desktop-viewer) provides the interaction model for the Python desktop app.

The [Python viewer and Qt-free browse API](../GIT_SOURCE.md#python-desktop-viewer) provide the same pinned browse workflow. The bundled
block-details panel exercises the extension seam. User and third-party script loading depends on the isolation design in the backlog.

1. Compare the Git browse path across Web, native Qt and Python Qt on a pinned revision and preserve a baseline for larger fixtures.
2. Qualify additional desktop platforms. Use the panel to inform notebook navigation, diagnostics, annotations and pluggable data sources.
3. Design syntax highlighting with a token-provider seam, a small multilingual conformance fixture and a large-file performance check.
   Include light, dark and high-contrast palettes, scaling, keyboard focus, and long path and signature behavior in cross-frontend visual checks.

## Done means

* Run one browse contract suite against the C++ API, Python package and JSONL adapter. Cover ref movement after opening, pagination, empty folders, invalid paths, unavailable revisions and selected backends, binary and oversized files, and block ranges. Exercise Unicode, CRLF and nested-block navigation, rapid selection changes, error display and closing during a request in both apps. Verify that a failing Python extension leaves browsing usable.
* Run the [exhaustive Git walk](../GIT_SOURCE.md#exhaustive-walk-baseline-and-optimization) against the Web, C++ and Python viewers at the same pinned revision. Start a session and paint the root, visit every folder and regular file, and wait for each block expansion to paint. Require matching path sets and expansion counts. Pair each libgit2 run with the same projected data in memory. Record fresh and warm runs, first-tree and first-file paint, p50 and p95 action latency, total time, peak memory, and time in Git reads, outlining and the binding or transport.
* Gate repeatable backend work with [Sub0Perf](../TESTING.md#small-and-large-backend-rows), including object reads, Git command counts and projection costs. Measure painted interaction latency on the reference host against the [existing viewer budgets](../AUTHORING.md#32-interactivity-budgets-the-viewers-kpis). Use the in-memory run to distinguish frontend costs from backend work when comparing delivery methods.

## Environment and constraints

Qualify Linux first. Keep headless builds independent of Qt and Python. Both desktop frontends use the typed C++ browse API in process. Web JSON and Wasm remain available for the existing browser comparison. Follow [AGENTS.md](../../AGENTS.md) for dependency downloads, test tiers and commits.
