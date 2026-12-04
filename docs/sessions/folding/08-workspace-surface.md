# F8 workspace surface

Backlog [folding and the workspace surface](../../BACKLOG.md). Design [FOLDING.md section 11](../../FOLDING.md#11-one-surface-the-project-as-a-flattened-view).
Requirements R-FOLD-15 to 21 and R-FOLD-34 to 37.

## Goal

Use F4's shared budget to show workspace and repository mounts as one folded document. The classic tree and flat text view share coordinates,
pins, selection and read policy.

## Left

1. Build the product view on the pinned rows proved by [the headless Squad and fixture runs](../../GIT_SOURCE.md#repeatable-headless-workspace-check).
   Use the same source addresses in the flat renderer, the tree and consumer requests. Combine open, detail and range requests with F4's budget.
2. Use the configure-time package manifest for CMake provenance. Keep dependency edges separate from containment and keep checkout paths local.
   Apply the workspace visibility scope before emitting any rows or counts. Treat dirty local files as a separate explicitly captured worktree pin.
3. Measure directory work as well as text reads. The current browse adapter materializes one immediate directory and pages the cached listing.
   Use `entriesListed` to verify the cost of opening a very wide folder, including caps and unknown counts where the source cannot page.
   Keep the folder-first order across continuation pages. Check a folder whose name sorts after more than one page of files.
4. Add edit routing for one authorized mounted source file and pinned revision, and verify whole-edit refusal across files and mounts.
   Retire equivalent presentation-only grouping when both views use the same row set.

## Done means

- The same qualified file, symbol and registered range resolve in the flat renderer and the classic tree. Text and row data repeat at fixed pins.
- Closed mounts read no file bodies. Sparse opens observe the stated source and budget bounds. Hidden mounts disclose no names or counts.
- A write is confined to one authorized file and pin. Workspace, repository, folder, dependency and run rows have no editable coordinates.

## Environment and constraints

Build outside both checkouts. The headless receiving fixture stays in the quick tier. Viewing uses explicit local mounts and performs no package fetches.
