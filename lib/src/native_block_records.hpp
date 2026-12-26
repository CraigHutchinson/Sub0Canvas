#pragma once
/// @file native_block_records.hpp
/// Internal version-1 wire records shared by the codec and its optional reflection verifier.

#include "sub0protocol/frame.hpp"
#include "sub0protocol/layout.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>

namespace sub0canvas::native_wire {

using sub0protocol::field;
using sub0protocol::Layout;

struct TableRecord {
    std::uint32_t requestedAt, requestedBytes, indexedAt, indexedBytes, ordinal, flags, unknownCount, blockCount, arenaBytes;
};

struct UnknownRecord {
    std::uint32_t revisionAt, revisionBytes, pathAt, pathBytes;
};

struct BlockRecord {
    std::uint32_t idAt, idBytes, pathAt, pathBytes, nameAt, nameBytes, signatureAt, signatureBytes, first, last;
};

#define S0_FIELD(T, Id, Member) field(Id, offsetof(T, Member), &T::Member, #Member)
inline constexpr Layout<TableRecord, 9> kTable({S0_FIELD(TableRecord, 1, requestedAt), S0_FIELD(TableRecord, 2, requestedBytes),
                                         S0_FIELD(TableRecord, 3, indexedAt), S0_FIELD(TableRecord, 4, indexedBytes),
                                         S0_FIELD(TableRecord, 5, ordinal), S0_FIELD(TableRecord, 6, flags), S0_FIELD(TableRecord, 7, unknownCount),
                                         S0_FIELD(TableRecord, 8, blockCount), S0_FIELD(TableRecord, 9, arenaBytes)});
inline constexpr Layout<UnknownRecord, 4> kUnknown({S0_FIELD(UnknownRecord, 1, revisionAt), S0_FIELD(UnknownRecord, 2, revisionBytes),
                                             S0_FIELD(UnknownRecord, 3, pathAt), S0_FIELD(UnknownRecord, 4, pathBytes)});
inline constexpr Layout<BlockRecord, 10> kBlock({S0_FIELD(BlockRecord, 1, idAt), S0_FIELD(BlockRecord, 2, idBytes),
                                           S0_FIELD(BlockRecord, 3, pathAt), S0_FIELD(BlockRecord, 4, pathBytes),
                                           S0_FIELD(BlockRecord, 5, nameAt), S0_FIELD(BlockRecord, 6, nameBytes),
                                           S0_FIELD(BlockRecord, 7, signatureAt), S0_FIELD(BlockRecord, 8, signatureBytes),
                                           S0_FIELD(BlockRecord, 9, first), S0_FIELD(BlockRecord, 10, last)});
#undef S0_FIELD

inline constexpr sub0protocol::Message kMessage{1, 1, sub0protocol::mixLayout(sub0protocol::mixLayout(kTable.fingerprint(), kUnknown.fingerprint()),
                                                                     kBlock.fingerprint())};
inline constexpr std::uint32_t kCut = 1;
inline constexpr auto kMaxLine = static_cast<std::uint32_t>(std::numeric_limits<int>::max());

}  // namespace sub0canvas::native_wire
