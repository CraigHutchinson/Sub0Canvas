#pragma once
/// @file block_row.hpp
/// The row both block tables hand out. A reader needs this and no block index.

#include <string_view>

namespace sub0canvas {

/// One row borrowed from the bytes passed to readBlockTable.
struct BlockRow
{
    std::string_view id, path, name, signature;
    int first = 0, last = 0;
};

}  // namespace sub0canvas
