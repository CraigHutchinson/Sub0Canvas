# Consumer guide: block identity

Rule numbers (S#) point into [spec.md](spec.md).

## 1. Follow blocks through edits

```cpp
#include "sub0canvas/block_index.hpp"

sub0canvas::BlockIndex index;
index.setBirthRevision(commit);          // names the revision new ids are born in (S2)
index.setTurn(1);
index.update("a.cpp", text);             // whole text, after every change
const auto* block = index.at("a.cpp", 12);
if (block) remember(block->id);
```

Later, ask where it is:

```cpp
if (const auto* now = index.resolve(id)) show(now->path, now->first);   // follows merges (S27)
else if (index.unplaced(id)) showByPathAndLine();                       // the reader or setting changed (S23)
else showOrphan();                                                      // the block is gone (S13)
```

**Your duties:**

* Give every path its whole text, and empty text when it is deleted or renamed away (S17).
* Within one change, update what shrank or went before what grew, or a moved block gets a new id (S14).
* Replaying commits yourself, give `kStartRevision` for where you start and then each commit's id, as the tool does, to get its ids (S3, S50).
* Store ids, not names or line numbers.

## 2. See what happened to a block

```cpp
for (const auto& e : sub0canvas::blockHistory(index, id)) print(e.turn, e.carry, e.path, e.name, e.detail);
```

From a repository, without writing code:

```bash
sub0canvas history --repo . --blocks-json -- .
```

```bash
sub0canvas snapshot --repo . --history 20 -- .
```

`history` prints the blocks at a revision. `snapshot` writes each turn's blocks and events, which the viewer shows as a block's timeline. They give a
function the same id when both start before it or both replay the commit that adds it (S50).

## 3. Serve old texts instead of holding them

Implement `TextSource::text(path, textId)` and set it before the first update (S34, S37). `lib/tests/test_block_index.cpp` has one over a map. A source keyed
by git objects keeps its own map from `textId` to object.

## 4. Record which lines changed

```cpp
#include "sub0canvas/hunks.hpp"

const auto hunks = sub0canvas::parseHunks(patch);                   // git diff -U0 --no-renames
const auto mapped = sub0canvas::mapHunks(hunks.at("a.cpp"), before, after);
```

`before` and `after` are the file's `{id, first, last}` at each revision. `mapped.byBlock` gives block-relative spans (S42).

## 5. Name large bodies by content

```cpp
sub0canvas::MemoryBodyStore bodies;
const auto id = bodies.put(text);        // the git blob id
const auto again = bodies.get(*id);
```

## 6. When something looks wrong

| you see | meaning | do |
|---|---|---|
| the same function has two ids in two outputs | one replay started after it was added and the other before (S50) | start both from the same revision |
| a moved function is new and the old one `merged` | the new file was updated first (S14) | order the updates (S15) |
| a renamed function is new and the old one `retired` | the body changed more than half, is under 3 tokens, or the old text was unavailable | nothing; ids are not guessed |
| an item says its function no longer exists | the id is retired with no successor (S13) | re-anchor it by hand |
| an item shows by line only after an upgrade | the id is unplaced (S23) | nothing; it returns when the reader sees it |
