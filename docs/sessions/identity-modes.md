# Follow-up session: identity modes

Backlog: "Known issues of captured blocks". Design: [block identity](../clean/block-identity/README.md), spec S3, S10, S50; [DECISIONS.md](../DECISIONS.md) section 9.

## Goal
A dedicated review of two behaviours that use cases may want differently, then the design of how a repository or a session chooses: how far block ids
agree across replays, and what brings back or moves an id. Design and review first; build what the review settles.

## Left
* **Agreement across replays.** Today replays agree on what both see. Full agreement ("the same id however deep a replay starts") serves several use cases
  (the owner, 2026-12-08); it needs a replay to reach each block's birth, so look at saving the index ([plan](../clean/block-identity/plan.md) P2).
* **Uncommitted blocks** take another id when committed; a mode should say whether that holds.
* **File renames** are an emptied path and a new one, so a heavy rewrite with a rename is a new block, though the replay knows the old path.
* **Revival.** Today another file needs a similar body; the same file needs only name and signature.
* **Explicit move and break:** a way for a person or tool to state that a block moved, or that a new one is not the old.
* **A config setting** in `.sub0canvas/config.json` for the mechanism, read per revision as the identity setting is, so every clone derives the same ids.

## Done means
The review is recorded; DECISIONS section 9's two rows are settled or restated; each chosen mode has a test through `snapshot` and `history`, and the block
identity spec states it.

## Environment and constraints
AGENTS.md. A change that alters ids is listed in INTEGRATION.md.
