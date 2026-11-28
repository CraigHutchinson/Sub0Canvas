#include "sub0canvas/native_block_table.hpp"
#include "sub0protocol/layout.hpp"

#include <limits>

namespace sub0canvas {
namespace {

using sub0protocol::Error;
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

#define S0_FIELD(T, Id, Member) field(Id, offsetof(T, Member), &T::Member)
constexpr Layout<TableRecord, 9> kTable({S0_FIELD(TableRecord, 1, requestedAt), S0_FIELD(TableRecord, 2, requestedBytes),
                                         S0_FIELD(TableRecord, 3, indexedAt), S0_FIELD(TableRecord, 4, indexedBytes),
                                         S0_FIELD(TableRecord, 5, ordinal), S0_FIELD(TableRecord, 6, flags), S0_FIELD(TableRecord, 7, unknownCount),
                                         S0_FIELD(TableRecord, 8, blockCount), S0_FIELD(TableRecord, 9, arenaBytes)});
constexpr Layout<UnknownRecord, 4> kUnknown({S0_FIELD(UnknownRecord, 1, revisionAt), S0_FIELD(UnknownRecord, 2, revisionBytes),
                                             S0_FIELD(UnknownRecord, 3, pathAt), S0_FIELD(UnknownRecord, 4, pathBytes)});
constexpr Layout<BlockRecord, 10> kBlock({S0_FIELD(BlockRecord, 1, idAt), S0_FIELD(BlockRecord, 2, idBytes),
                                           S0_FIELD(BlockRecord, 3, pathAt), S0_FIELD(BlockRecord, 4, pathBytes),
                                           S0_FIELD(BlockRecord, 5, nameAt), S0_FIELD(BlockRecord, 6, nameBytes),
                                           S0_FIELD(BlockRecord, 7, signatureAt), S0_FIELD(BlockRecord, 8, signatureBytes),
                                           S0_FIELD(BlockRecord, 9, first), S0_FIELD(BlockRecord, 10, last)});
#undef S0_FIELD

constexpr sub0protocol::Message kMessage{1, 1, sub0protocol::mixLayout(sub0protocol::mixLayout(kTable.fingerprint(), kUnknown.fingerprint()),
                                                                     kBlock.fingerprint())};
constexpr std::uint32_t kCut = 1;
constexpr auto kMaxLine = static_cast<std::uint32_t>(std::numeric_limits<int>::max());
constexpr std::size_t kFixedBytes = sub0protocol::headerBytes + sizeof(TableRecord);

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

template<std::size_t Size>
std::span<std::byte, Size> nextRecord(std::span<std::byte>& section)
{
    const auto bytes = section.first<Size>();
    section = section.subspan(Size);
    return bytes;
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

std::expected<std::vector<std::byte>, Error> writeNativeBlockTable(std::string_view requestedRevision, const Replayed& state)
{
    if (!sub0protocol::nativeSupported) return std::unexpected(Error::unsupportedPlatform);
    if (state.ordinal < 0) return std::unexpected(Error::invalidPayload);
    const auto blocks = state.index.all();
    std::size_t available = sub0protocol::maxFrameBytes - kFixedBytes;
    if (state.unknown.size() > available / sizeof(UnknownRecord)) return std::unexpected(Error::tooLarge);
    available -= state.unknown.size() * sizeof(UnknownRecord);
    if (blocks.size() > available / sizeof(BlockRecord)) return std::unexpected(Error::tooLarge);
    available -= blocks.size() * sizeof(BlockRecord);
    const auto add = [&](std::size_t size) {
        if (size > available) return false;
        available -= size;
        return true;
    };
    if (!add(requestedRevision.size()) || !add(state.revision.size())) return std::unexpected(Error::tooLarge);
    for (const auto& u : state.unknown)
        if (!add(u.revision.size()) || !add(u.path.size())) return std::unexpected(Error::tooLarge);
    std::string_view lastPath;
    for (const auto* b : blocks) {
        if (b->path.empty() || b->first < 1 || b->last < b->first) return std::unexpected(Error::invalidPayload);
        if (!add(b->id.size()) || (b->path != lastPath && !add(b->path.size())) || !add(b->name.size()) || !add(b->signature.size()))
            return std::unexpected(Error::tooLarge);
        lastPath = b->path;
    }

    std::vector<std::byte> result(sub0protocol::maxFrameBytes - available);
    auto records = std::span{result};
    const auto header = nextRecord<sub0protocol::headerBytes>(records);
    const auto written = sub0protocol::writeHeader(header, kMessage, records.size());
    if (!written) return std::unexpected(written.error());
    const auto table = nextRecord<sizeof(TableRecord)>(records);
    auto arena = records.subspan(state.unknown.size() * sizeof(UnknownRecord) + blocks.size() * sizeof(BlockRecord));
    std::uint32_t at = 0;
    const auto append = [&](std::string_view value) {
        const auto start = at;
        if (!value.empty()) std::memcpy(arena.data() + at, value.data(), value.size());
        at += static_cast<std::uint32_t>(value.size());
        return start;
    };
    const auto width = [](std::string_view s) { return static_cast<std::uint32_t>(s.size()); };
    const auto requestedAt = append(requestedRevision);
    const auto indexedAt = append(state.revision);
    kTable.write(table, {requestedAt, width(requestedRevision), indexedAt, width(state.revision), static_cast<std::uint32_t>(state.ordinal),
                         state.historyCut ? kCut : 0, static_cast<std::uint32_t>(state.unknown.size()), static_cast<std::uint32_t>(blocks.size()),
                         static_cast<std::uint32_t>(arena.size())});
    for (const auto& u : state.unknown)
        kUnknown.write(nextRecord<sizeof(UnknownRecord)>(records), {append(u.revision), width(u.revision), append(u.path), width(u.path)});
    lastPath = {};
    std::uint32_t pathAt = 0;
    for (const auto* b : blocks) {
        if (b->path != lastPath) {
            pathAt = append(b->path);
            lastPath = b->path;
        }
        kBlock.write(nextRecord<sizeof(BlockRecord)>(records), {append(b->id), width(b->id), pathAt, width(b->path), append(b->name), width(b->name),
                                                       append(b->signature), width(b->signature), static_cast<std::uint32_t>(b->first),
                                                       static_cast<std::uint32_t>(b->last)});
    }
    return result;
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
