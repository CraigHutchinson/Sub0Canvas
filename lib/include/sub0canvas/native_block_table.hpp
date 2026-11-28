#pragma once
/// @file native_block_table.hpp
/// Same-architecture live block projection for native Canvas consumers.

#include "sub0canvas/block_table.hpp"
#include "sub0protocol/frame.hpp"

#include <optional>

namespace sub0canvas {

/// A read-only table. Keep the input buffer alive and unchanged for this view and every borrowed string.
class NativeBlockTable
{
public:
    [[nodiscard]] std::string_view requestedRevision() const { return requested_; }
    [[nodiscard]] std::string_view indexedRevision() const { return indexed_; }
    [[nodiscard]] int ordinal() const { return ordinal_; }
    [[nodiscard]] bool historyCut() const { return historyCut_; }
    [[nodiscard]] std::size_t unknownCount() const;
    [[nodiscard]] std::size_t blockCount() const;
    /// Read one missing object in replay order, or nullopt outside the table.
    [[nodiscard]] std::optional<std::pair<std::string_view, std::string_view>> unknown(std::size_t i) const;
    /// Read one block in index order, or nullopt outside the table.
    [[nodiscard]] std::optional<BlockRow> block(std::size_t i) const;

private:
    NativeBlockTable() = default;
    friend std::expected<NativeBlockTable, sub0protocol::Error> readNativeBlockTable(std::span<const std::byte>);

    std::string_view requested_, indexed_, arena_;
    std::span<const std::byte> unknown_, blocks_;
    int ordinal_ = 0;
    bool historyCut_ = false;
};

/// Write one native frame from a scoped replay. The return value owns its bytes.
[[nodiscard]] std::expected<std::vector<std::byte>, sub0protocol::Error> writeNativeBlockTable(std::string_view requestedRevision,
                                                                                             const Replayed& state);

/// Validate one native frame without allocating. The returned view borrows bytes.
[[nodiscard]] std::expected<NativeBlockTable, sub0protocol::Error> readNativeBlockTable(std::span<const std::byte> bytes);

}  // namespace sub0canvas
