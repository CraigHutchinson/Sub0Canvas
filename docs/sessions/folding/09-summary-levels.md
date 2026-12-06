# Summary levels across the Canvas

[Affected folding contract](../../FOLDING.md#42-detail-levels) · [Saved views](../../VIEWS.md#9-saved-definitions-composition-and-catalog-review)

## Astra review and design

Use the native outline's scope ID and parent relation for structural requests. Use intervals for source ranges and set algebra.
A file, a heading, and a container may cover the same lines while each has its own level and ancestors.

Keep the existing serialized Line, Names, Signatures, Declarations, and Full levels. Providers supply a hierarchy and the source
coordinates of each header. The planner decides how each grade renders. A code declaration and a Markdown heading both supply
context. At Declarations, a Markdown section can show its own prose while summarizing its child sections. Equal rendering at
adjacent grades is valid. The browser can join a visible header and its following body fold while keeping their source coordinates.

Use exact summary levels as the portable intent. Signed steps are bounded arithmetic on a logical level and resolve to an exact
level. A scope can need visible ancestor context to reach its chosen level. Preserve the visible-context action for callers that
want to skip grades with identical rows. Keep **Fold back** as an undo of an action and its dependents.

## Application scope

One summary level controls a scope. Application is independent and selects **target**, **children**, or **subtree**.
An assignment to direct children leaves the parent level as selected. A collapsed ancestor can keep those child levels
masked until it is opened. A target-only change preserves child overrides. A subtree change assigns a level to every scope
in that subtree. Signed changes use the logical levels before the command, with saturation at both ends.

The lab exposes this with a level strip and an explicit application selector. Drag a sidebar level chip horizontally to
preview a different level and vertically to preview a different application scope. Release commits one request and
cancelling leaves the prior state in place. The same explicit controls remain available for keyboard use. The lab sends exact `setFoldLevel` commands with a target, level and application scope.
The editable action history supplies individual replay requests. The raw view request reduces the history against the pinned projection.

## Remaining integration

1. The structured full-file response now reports requested and effective levels and typed outcomes for the root and explicit scope actions.
   Preserve these results in cropped saved-view projections and reconcile outcomes across mixed-grade spans.
2. Resolve a saved-view relative action once against its chosen scope baseline before projecting mixed spans. Carry the absolute
   request through each span and preserve authorization, coverage, and source pins. The current transport accepts an explicit
   reference level for this case. Saving a view remains an explicit step that persists absolute intent.
3. Apply the same scope and level actions to the F8 tree and flat workspace projection. Migrate the existing section, region, and
   focus presets with consumer parity tests. Retire duplicate rendering paths after the last consumer migrates.
4. Prove the model over Python, CMake, C++, Markdown, and plain text. Include equal-span structural scopes, independent sibling
   levels, missing selectors, saturating steps, saved mixed grades, pinned coordinates, and budget refusal. Add deterministic work
   metrics for targeted scope edits when one projection serves both the workspace and saved views.

## Review follow-up, 2026-12-06

Use a three-line Python function with a body that exceeds a one-byte budget. Set its scope to Full, then request Full for the file at Signatures.
The final result must retain the file request's `budgetRefused` outcome and report `effective: line` when the workspace or file budget
materializes a whole-file line summary. A partial budget cut may instead leave the effective level absent. Verify the JSON and native structure
against the rendered rows, and preserve that distinction when cropped views gain typed results.
