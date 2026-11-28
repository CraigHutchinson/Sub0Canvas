# Follow-up session: native and Python desktop viewers

Backlog: [Desktop viewers](../BACKLOG.md#desktop-viewers). Design: [Git replay and frontends](../BACKBONE.md#git-replay-and-frontends) and [Web V1a](../AUTHORING.md#7-slices).

## Goal

Give people a read-only desktop viewer for a local Git revision and give Python users a reusable API for scripts, notebooks and viewer extensions. The Web viewer is the current frontend. Develop the desktop viewers alongside Web V1a, using the same C++ browse and language-provider code.

## Left

1. **Shared C++ browse session.** Move the browse logic behind a toolkit-independent API in `sub0canvas::io`. The session opens a repository at a resolved commit, exposes that pinned revision, lists a folder page, and returns file text with ordered block metadata and canonical source ranges. Keep the existing 128-entry page size, 256 KiB display limit and text, binary, oversized and unavailable results. Keep the existing CLI default and offer explicit libgit2 selection when compiled. Route the JSONL worker through the same API and preserve its response shape. Resolve the ref once per session and use the block discovery providers already used by Sub0Canvas.
2. **Native desktop viewer.** Build an optional Qt 6 Widgets C++ app that calls the typed API directly. Open a repository and revision, page folders on expansion, open a file and expand or select outline blocks to navigate source. Load tree pages on demand and render the active file and its outline. Run requests on a session worker, apply results on the UI thread, and discard stale replies after selection changes or session close. Convert canonical positions to widget positions at display time.
3. **Python API and desktop viewer.** Ship an optional pybind11 package importable without Qt, plus a PySide6 app with the native viewer's browse workflow. The package exposes a context-managed `BrowseSession` and typed results for tree pages, files and blocks. Return Python-owned values and release the GIL around blocking backend calls. Keep UI changes on the Qt thread. Include a script that walks a repository and summarizes outlines using the package alone.
4. **Python extension pilot.** Expose a `ViewerContext` with the pinned revision, current file and block selection, and read-only browse access. Let explicitly enabled local plugins register a command and a dock panel. Ship a panel that summarizes the selected block's outline and updates with selection. Catch and report plugin exceptions while keeping browsing usable. Document that enabled plugins run with the user's Python process permissions.
5. **Follow-up scope.** Qualify Windows and macOS after Linux. Use the pilot to design notebook-to-viewer navigation, diagnostics and annotation panels, and pluggable data sources. Route repository writes, shared comments and live updates through the existing [authoring](../AUTHORING.md#7-slices) and [session](../VIEWS.md) milestones.

## Done means

* Run one browse contract suite against the C++ API, Python package and JSONL adapter. Cover ref movement after opening, pagination, empty folders, invalid paths, unavailable revisions and selected backends, binary and oversized files, and block ranges. Exercise Unicode, CRLF and nested-block navigation, rapid selection changes, error display and closing during a request in both apps. Verify that a failing Python extension leaves browsing usable.
* Run the [exhaustive Git walk](../GIT_SOURCE.md#exhaustive-walk-baseline-and-optimization) against the Web, C++ and Python viewers at the same pinned revision. Start a session and paint the root, visit every folder and regular file, and wait for each block expansion to paint. Require matching path sets and expansion counts. Pair each libgit2 run with the same projected data in memory. Record fresh and warm runs, first-tree and first-file paint, p50 and p95 action latency, total time, peak memory, and time in Git reads, outlining and the binding or transport.
* Gate repeatable backend work with [Sub0Perf](../TESTING.md#small-and-large-backend-rows), including object reads, Git command counts and projection costs. Measure painted interaction latency on the reference host against the [existing viewer budgets](../AUTHORING.md#32-interactivity-budgets-the-viewers-kpis). Use the in-memory run to distinguish frontend costs from backend work when comparing delivery methods.

## Environment and constraints

Qualify Linux first. Keep headless builds independent of Qt and Python. Both desktop frontends use the typed C++ browse API in process. Web JSON and Wasm remain available for the existing browser comparison. Follow [AGENTS.md](../../AGENTS.md) for dependency downloads, test tiers and commits.
