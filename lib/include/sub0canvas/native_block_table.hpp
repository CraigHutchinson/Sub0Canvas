#pragma once
/// @file native_block_table.hpp
/// Same-architecture live block projection for native Canvas consumers: the writer, with the reader (native_block_reader.hpp).

#include "sub0canvas/block_table.hpp"
#include "sub0canvas/native_block_reader.hpp"

#include <vector>

namespace sub0canvas {

/// Write one native frame from a scoped replay. The return value owns its bytes.
[[nodiscard]] std::expected<std::vector<std::byte>, sub0protocol::Error> writeNativeBlockTable(std::string_view requestedRevision,
                                                                                             const Replayed& state);

}  // namespace sub0canvas
