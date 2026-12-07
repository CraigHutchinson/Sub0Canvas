#pragma once
// A block and its history as JSON: the part of the projection (projection.hpp) that needs only the block index. Internal: simdjson stays out of public headers.
#include "json_util.hpp"
#include "sub0canvas/block_index.hpp"

#include <string_view>
#include <vector>

namespace sub0canvas::projection {

/// The format's name for how a block carried over.
[[nodiscard]] std::string_view carryName(Carry carry);
/// A block: `{id, path, name, signature, first, last}`. Never its token sets.
void writeBlock(json::Writer& w, const Block& b);
/// The same members into an object the caller has open, for an answer that adds its own (the Git source's `reference`).
void writeBlockMembers(json::Writer& w, const Block& b);
/// One line of the index's history: `{turn, carry, id, path, name, detail}`.
void writeBlockEvent(json::Writer& w, const BlockEvent& e);
/// Event `i` of a block index as the projection's object, without building a BlockEvent (a friend of BlockIndex; the query's `events` operation).
void writeIndexEvent(json::Writer& w, const BlockIndex& index, std::size_t i);
/// The same from its parts (views, so a compact log writes without building a `BlockEvent` per line); `carry` is the carry's name. `hunks`, when non-null and
/// non-empty, is written as `hunks`: `[[oldStart, oldLen, newStart, newLen], ...]`, block-relative (hunks.hpp).
void writeBlockEventParts(json::Writer& w, int turn, std::string_view carry, std::string_view id, std::string_view path, std::string_view name, std::string_view detail,
                           const std::vector<HunkSpan>* hunks = nullptr);

}  // namespace sub0canvas::projection
