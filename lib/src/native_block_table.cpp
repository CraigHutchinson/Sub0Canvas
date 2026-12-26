#include "sub0canvas/native_block_table.hpp"
#include "native_block_records.hpp"

#include <cstdint>
#include <cstring>

namespace sub0canvas {
namespace {

using sub0protocol::Error;
using namespace native_wire;

constexpr std::size_t kFixedBytes = sub0protocol::headerBytes + sizeof(TableRecord);

template<std::size_t Size>
std::span<std::byte, Size> nextRecord(std::span<std::byte>& section)
{
    const auto bytes = section.first<Size>();
    section = section.subspan(Size);
    return bytes;
}

}  // namespace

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

}  // namespace sub0canvas
