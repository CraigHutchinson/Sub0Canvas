#pragma once
// The library's one 64-bit hash (internal, not installed): block birth ids, text ids and diagnostic keys.

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace sub0canvas::hashing {

using Hash = std::uint64_t;

constexpr Hash kMul = 0x9FB21C651E98DF25ULL;

[[nodiscard]] constexpr Hash mix64(Hash x)
{
    x ^= x >> 32;
    x *= 0xD6E8FEB86659FD93ULL;
    x ^= x >> 32;
    x *= 0xD6E8FEB86659FD93ULL;
    x ^= x >> 32;
    return x;
}

/// A 64-bit hash of bytes that is the same on every machine and run: little-endian reads composed by hand, no `std::hash` (A16: ids derived from it must agree
/// across clones).
[[nodiscard]] inline Hash hashBytes(const char* p, std::size_t n, Hash seed = 0)
{
    Hash h = seed ^ (static_cast<Hash>(n) * 0x9E3779B97F4A7C15ULL);
    const auto* u = reinterpret_cast<const unsigned char*>(p);
    while (n >= 8) {
        const Hash v = static_cast<Hash>(u[0]) | static_cast<Hash>(u[1]) << 8 | static_cast<Hash>(u[2]) << 16 | static_cast<Hash>(u[3]) << 24 | static_cast<Hash>(u[4]) << 32 |
                       static_cast<Hash>(u[5]) << 40 | static_cast<Hash>(u[6]) << 48 | static_cast<Hash>(u[7]) << 56;
        h = (h ^ v) * kMul;
        h ^= h >> 29;
        u += 8;
        n -= 8;
    }
    if (n > 0) {
        Hash v = 0;
        for (std::size_t i = 0; i < n; ++i) v |= static_cast<Hash>(u[i]) << (8 * i);
        h = (h ^ v) * kMul;
        h ^= h >> 29;
    }
    return mix64(h);
}

[[nodiscard]] inline Hash hashView(std::string_view s, Hash seed = 0) { return hashBytes(s.data(), s.size(), seed); }

}  // namespace sub0canvas::hashing
