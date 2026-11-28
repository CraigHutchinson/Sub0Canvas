#pragma once
/// @file frame.hpp
/// Same-architecture frames, adapted from Sub0Pub's IPC framing (MIT, see protocol/LICENSE).

#include <bit>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string_view>

namespace sub0protocol {

inline constexpr std::size_t headerBytes = 32;
inline constexpr std::size_t maxFrameBytes = 64U * 1024 * 1024;
inline constexpr bool nativeSupported = CHAR_BIT == 8 && std::endian::native == std::endian::little;

struct Message {
    std::uint16_t kind;
    std::uint16_t schema;
    std::uint64_t layout;
};

enum class Error {
    unsupportedPlatform, tooLarge, truncated, trailingBytes, invalidMagic, unsupportedVersion, wrongMessage,
    incompatibleLayout, invalidHeader, invalidPayload
};

/// Stable diagnostic for a frame or payload failure.
[[nodiscard]] std::string_view describe(Error error);

/// Fill a header for a buffer with exactly payloadBytes bytes after it.
[[nodiscard]] std::expected<void, Error> writeHeader(std::span<std::byte, headerBytes> out, Message message, std::size_t payloadBytes);

/// Check one complete frame and borrow its payload from bytes.
[[nodiscard]] std::expected<std::span<const std::byte>, Error> readFrame(std::span<const std::byte> bytes, Message expected);

}  // namespace sub0protocol
