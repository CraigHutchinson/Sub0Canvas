#include "sub0protocol/frame.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

namespace sub0protocol {
namespace {

constexpr std::array<char, 8> kMagic{'S', '0', 'N', 'A', 'T', 'I', 'V', 'E'};
constexpr std::uint16_t kVersion = 1;

template<class T>
void put(std::span<std::byte> out, std::size_t offset, T number)
{
    for (std::size_t i = 0; i < sizeof(T); ++i) {
        out[offset + i] = static_cast<std::byte>(number & 0xffU);
        number >>= 8;
    }
}

template<class T>
T get(std::span<const std::byte> bytes, std::size_t offset)
{
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < sizeof(T); ++i)
        value |= std::to_integer<std::uint64_t>(bytes[offset + i]) << (i * 8);
    return static_cast<T>(value);
}

}  // namespace

std::string_view describe(Error error)
{
    using enum Error;
    switch (error) {
    case unsupportedPlatform: return "native protocol requires an 8-bit-byte little-endian host";
    case tooLarge: return "native frame exceeds its byte limit";
    case truncated: return "truncated native frame";
    case trailingBytes: return "trailing bytes after native frame";
    case invalidMagic: return "invalid native frame magic";
    case unsupportedVersion: return "unsupported native frame version";
    case wrongMessage: return "unsupported native message or schema";
    case incompatibleLayout: return "incompatible native record layout";
    case invalidHeader: return "invalid native frame header";
    case invalidPayload: return "invalid native frame payload";
    }
    return "unknown native protocol error";
}

std::expected<void, Error> writeHeader(std::span<std::byte, headerBytes> out, Message message, std::size_t payloadBytes)
{
    if (!nativeSupported) return std::unexpected(Error::unsupportedPlatform);
    if (payloadBytes > maxFrameBytes - headerBytes) return std::unexpected(Error::tooLarge);
    std::memcpy(out.data(), kMagic.data(), kMagic.size());
    put(out, 8, kVersion);
    put(out, 10, message.kind);
    put(out, 12, message.schema);
    put(out, 14, std::uint16_t{});
    put(out, 16, static_cast<std::uint64_t>(payloadBytes));
    put(out, 24, message.layout);
    return {};
}

std::expected<std::span<const std::byte>, Error> readFrame(std::span<const std::byte> bytes, Message expected)
{
    if (!nativeSupported) return std::unexpected(Error::unsupportedPlatform);
    if (bytes.size() > maxFrameBytes) return std::unexpected(Error::tooLarge);
    if (bytes.size() < headerBytes) return std::unexpected(Error::truncated);
    if (std::memcmp(bytes.data(), kMagic.data(), kMagic.size()) != 0) return std::unexpected(Error::invalidMagic);
    if (get<std::uint16_t>(bytes, 8) != kVersion) return std::unexpected(Error::unsupportedVersion);
    if (get<std::uint16_t>(bytes, 10) != expected.kind || get<std::uint16_t>(bytes, 12) != expected.schema)
        return std::unexpected(Error::wrongMessage);
    if (get<std::uint16_t>(bytes, 14) != 0) return std::unexpected(Error::invalidHeader);
    if (get<std::uint64_t>(bytes, 24) != expected.layout) return std::unexpected(Error::incompatibleLayout);
    const auto length = get<std::uint64_t>(bytes, 16);
    if (length > maxFrameBytes - headerBytes) return std::unexpected(Error::tooLarge);
    const auto payload = bytes.subspan(headerBytes);
    if (length > payload.size()) return std::unexpected(Error::truncated);
    if (length < payload.size()) return std::unexpected(Error::trailingBytes);
    return payload;
}

}  // namespace sub0protocol
