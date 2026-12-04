# Follow-up session: a multi-repository folded workspace

Backlog [folding and the F8 workspace spike](../../BACKLOG.md).
Design [FOLDING.md section 11.10](../../FOLDING.md#1110-workspaces-and-repository-mounts). Requirements R-FOLD-34 to R-FOLD-37.

## Goal

Prove that a read-only workspace can compose several pinned Git sources and expose one structured fold selection for a flat text view and a
conventional tree. Use Sub0Squad and the Sub0Canvas source that its CPM configuration actually resolves. Make the receiving test independent of a browser.

## Left

1. Use a small two-repository repeatable fixture for normal CI. Keep a local dogfood arm on the Squad build. Start from explicit allowlisted mounts.
   Use a configure-time manifest to join resolved CPM package names to mounts. Capture declaration spans separately with the CMake grammar. Preserve unresolved
   declarations and label evidence from local overrides. Treat dirty paths as workspace inputs that need a captured snapshot or a separately labelled Git pin.
2. Build the read-only structured composition above the existing source adapters. Include two workspace roots in the fixture, duplicate display names and
   mount names and relative paths, overlapping package references, a cycle, an unavailable package and a hidden mount. Route explicit opens to their mounted source.
3. Use the same data to verify flat order and tree selection without a browser. Stable IDs and order are independent of a given render or transport.
   Land the first product surface with F8 and use F4's budget to choose levels. Bring structured targets to the viewer and retire equivalent
   presentation-specific grouping once both views use the shared model.

## Done means

- Both presentations resolve the same qualified file and symbol with file-local coordinates, and reject a bare ambiguous address. Repeating a fixed
  manifest and pin vector yields identical data and flat text after a branch tip moves.
- Collapsed mounts read zero file bodies. Opening one mount and one file reads one bounded child page and one file, apart from explicit provenance reads.
  Unavailable or hidden sources disclose no out-of-scope names or counts. Shared and cyclic dependency links never duplicate a mount.
- Derived rows carry no edit coordinates. Cross-mount or cross-file edit attempts are refused whole when F8 adds write routing.

The [Squad dogfood run](../../GIT_SOURCE.md#squad-dogfood-and-workspace-probe) records the initial probe and the separate CMake language work.

## Environment and constraints

Build outside both checkouts. Keep the spine and production data model in C++. The spike uses pinned, read-only local Git sources and explicit mounts,
with no package download during viewing. Fetch the MIT CMake grammar through the repository's CPM mechanism when the CMake provider lands.
