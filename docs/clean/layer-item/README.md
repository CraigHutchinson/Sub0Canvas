# Block: layer item

The unit every layer is made of: one **item** (an issue, a review note, a plan step, a prose description) with a stable identity, a place in its layer, text, the places it
belongs to (**anchors**), and, when a store holds it, a lifecycle state, tags, typed links to other items and open data. This block is the item's **shape and its JSON forms**.
How items change over time (events) is [log and store](../BLOCK_MAP.md), where an anchor points is [anchors and resolver](../BLOCK_MAP.md), the document that carries layers is [layered document](../BLOCK_MAP.md).

**Status:** the shape is built. Rules enforced in JavaScript are tested here. Rules enforced in C++ are read from the code and cite the C++ tests, **which could not be run in this session** (the available GCC 13 lacks C++23 `<print>`).
The item exists in five writers and under two names for identity; that is the block's main finding ([design.md](design.md), [plan.md](plan.md) P1, P2).

| file | what it holds |
|---|---|
| [spec.md](spec.md) | the promise, as numbered rules L1 to L18, L12a |
| [consumer.md](consumer.md) | producing, reading and displaying items; diagnosis |
| [design.md](design.md) | the five representations, decisions, limits |
| [plan.md](plan.md) | open work |
| [provenance.md](provenance.md) | sources, conflicts, removal ledger |

**Owns (code):** `lib/include/sub0canvas/layer.hpp`, `lib/src/layer.cpp`, `lib/src/layer_json.hpp` (module `layers`); the item types in `store.hpp` (`StoredItem`, `Link`, `ItemState`, `ItemInput`); the item's use of `link_policy.hpp` (`LinkHealth`) and `source_anchor.hpp` (`DocumentAnchor`), whose rules belong to other blocks;
the item writers in `lib/src/snapshot.cpp`; the item reading in `src/model.js` (`validateTurn`'s layer part, `normaliseLayers`).
**Tests:** `test/layer-item.test.js` (T13, run); `lib/tests/test_store.cpp`, `lib/tests/test_query.cpp` (C++, not run here).
