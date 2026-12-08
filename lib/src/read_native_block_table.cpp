#include "sub0canvas/native_block_reader.hpp"
#include "native_block_records.hpp"

#include <cstdint>

namespace sub0canvas {
namespace {

using sub0protocol::Error;
using namespace native_wire;

bool contains(std::string_view arena, std::uint32_t at, std::uint32_t size)
{
    return static_cast<std::uint64_t>(at) + size <= arena.size();
}

/// Only used after validation, while the input is immutable.
std::string_view textAt(std::string_view arena, std::uint32_t at, std::uint32_t size)
{
    return {arena.data() + at, size};
}

template<class T>
std::span<const std::byte, sizeof(T)> recordAt(std::span<const std::byte> section, std::size_t row)
{
    return std::span<const std::byte, sizeof(T)>{section.data() + row * sizeof(T), sizeof(T)};
}

}  // namespace

std::size_t NativeBlockTable::unknownCount() const { return unknown_.size() / sizeof(UnknownRecord); }
std::size_t NativeBlockTable::blockCount() const { return blocks_.size() / sizeof(BlockRecord); }

std::optional<std::pair<std::string_view, std::string_view>> NativeBlockTable::unknown(std::size_t i) const
{
    if (i >= unknownCount()) return std::nullopt;
    const auto u = kUnknown.load(recordAt<UnknownRecord>(unknown_, i));
    return std::pair{textAt(arena_, u.revisionAt, u.revisionBytes), textAt(arena_, u.pathAt, u.pathBytes)};
}

std::optional<BlockRow> NativeBlockTable::block(std::size_t i) const
{
    if (i >= blockCount()) return std::nullopt;
    const auto b = kBlock.load(recordAt<BlockRecord>(blocks_, i));
    return BlockRow{textAt(arena_, b.idAt, b.idBytes), textAt(arena_, b.pathAt, b.pathBytes), textAt(arena_, b.nameAt, b.nameBytes),
                    textAt(arena_, b.signatureAt, b.signatureBytes), static_cast<int>(b.first), static_cast<int>(b.last)};
}

std::expected<NativeBlockTable, Error> readNativeBlockTable(std::span<const std::byte> bytes)
{
    const auto frame = sub0protocol::readFrame(bytes, kMessage);
    if (!frame) return std::unexpected(frame.error());
    if (frame->size() < sizeof(TableRecord)) return std::unexpected(Error::invalidPayload);
    const auto decoded = kTable.read(frame->first<sizeof(TableRecord)>());
    if (!decoded) return std::unexpected(Error::invalidPayload);
    const auto& table = *decoded;
    if ((table.flags & ~kCut) != 0 || table.ordinal > kMaxLine) return std::unexpected(Error::invalidPayload);

    auto rest = frame->subspan(sizeof(TableRecord));
    NativeBlockTable result;
    if (table.unknownCount > rest.size() / sizeof(UnknownRecord)) return std::unexpected(Error::invalidPayload);
    result.unknown_ = rest.first(static_cast<std::size_t>(table.unknownCount) * sizeof(UnknownRecord));
    rest = rest.subspan(result.unknown_.size());
    if (table.blockCount > rest.size() / sizeof(BlockRecord)) return std::unexpected(Error::invalidPayload);
    result.blocks_ = rest.first(static_cast<std::size_t>(table.blockCount) * sizeof(BlockRecord));
    rest = rest.subspan(result.blocks_.size());
    if (rest.size() != table.arenaBytes) return std::unexpected(Error::invalidPayload);
    const std::string_view arena{reinterpret_cast<const char*>(rest.data()), rest.size()};
    if (!contains(arena, table.requestedAt, table.requestedBytes) || !contains(arena, table.indexedAt, table.indexedBytes))
        return std::unexpected(Error::invalidPayload);
    for (std::size_t i = 0; i < table.unknownCount; ++i) {
        const auto row = kUnknown.read(recordAt<UnknownRecord>(result.unknown_, i));
        if (!row) return std::unexpected(Error::invalidPayload);
        const auto& u = *row;
        if (!contains(arena, u.revisionAt, u.revisionBytes) || !contains(arena, u.pathAt, u.pathBytes))
            return std::unexpected(Error::invalidPayload);
    }
    unsigned invalid = 0;
    for (std::size_t i = 0; i < table.blockCount; ++i) {
        const auto row = recordAt<BlockRecord>(result.blocks_, i);
        const auto b = kBlock.load(row);
        // Accumulate independent checks without branches in the common path.
        invalid |= !kBlock.paddingIsZero(row);
        invalid |= !contains(arena, b.idAt, b.idBytes);
        invalid |= !contains(arena, b.pathAt, b.pathBytes);
        invalid |= !contains(arena, b.nameAt, b.nameBytes);
        invalid |= !contains(arena, b.signatureAt, b.signatureBytes);
        invalid |= b.pathBytes == 0;
        invalid |= b.first == 0;
        invalid |= b.last < b.first;
        invalid |= b.last > kMaxLine;
    }
    if (invalid != 0) return std::unexpected(Error::invalidPayload);
    result.arena_ = arena;
    result.requested_ = textAt(arena, table.requestedAt, table.requestedBytes);
    result.indexed_ = textAt(arena, table.indexedAt, table.indexedBytes);
    result.ordinal_ = static_cast<int>(table.ordinal);
    result.historyCut_ = (table.flags & kCut) != 0;
    return result;
}

}  // namespace sub0canvas
