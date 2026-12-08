# What a change of provider does to identity

How the blocks of a file are found is the [block discovery](clean/block-discovery/README.md) block. This file keeps one section, until the block
identity block takes it over ([block map](clean/BLOCK_MAP.md), B4).

## 4.6 What a change of provider does to identity

A provider switch can change both names and spans. A snapshot reports the sorted provider versions in use by the index, for example
`index.outliners: {"cpp": ["treesitter-cpp@2"]}`. An array can contain more than one version while a caller reindexes files after a registry change.

An index rechecks a path when its registry changes even if its contents have the same hash. On identical contents it first pairs matching declarations by
line and signature, then reconciles overlapping blocks by signature, name and body. The per-file reconciliation report records the turn, old and new providers,
carried IDs, new IDs and unplaced IDs. Unplaced identities have no live span and remain eligible to return in the same file without a retirement or merge event. When
the bytes change in the same update (an edit that moves a file to another language, or the first edit after an upgrade), a declaration line that is one block's
on each side pairs them, an unmatched block whose declaration line no new block has is held unplaced too, and the rest follow the ordinary retirement or
merge rules and write those events.

Name lookup uses the provider's exact qualified and local names. Literal punctuation in a heading, command or declaration remains part of that name.
