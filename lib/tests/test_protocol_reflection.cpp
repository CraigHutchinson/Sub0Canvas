#include "native_block_records.hpp"
#include "verify_reflection.hpp"

#include <cstdint>

using namespace sub0canvas::native_wire;
using namespace sub0protocol;

static_assert(reflectionMatches(kTable));
static_assert(reflectionMatches(kUnknown));
static_assert(reflectionMatches(kBlock));

namespace {

struct alignas(8) Padded { std::uint8_t tag; std::uint32_t value; };
constexpr auto tag = field(1, offsetof(Padded, tag), &Padded::tag, "tag");
constexpr auto value = field(2, offsetof(Padded, value), &Padded::value, "value");

constexpr Layout<Padded, 2, 1> kPadded({tag, value}, {{Padding{1, 3}}});
static_assert(reflectionMatches(kPadded));
static_assert(kPadded.fingerprint() == 0x7ffc62bec6b52fe6ULL);

constexpr Layout<Padded, 1, 1> kMissingMember({tag}, {{Padding{1, 7}}});
static_assert(!reflectionMatches(kMissingMember));

constexpr Layout<Padded, 2, 1> kWrongOffset(
    {field(1, 3, &Padded::tag, "tag"), value}, {{Padding{0, 3}}});
static_assert(!reflectionMatches(kWrongOffset));

constexpr Layout<Padded, 2, 2> kWrongPadding({tag, value}, {{Padding{1, 2}, Padding{3, 1}}});
static_assert(!reflectionMatches(kWrongPadding));

struct alignas(8) BitField { std::uint8_t tag; std::uint8_t : 1; std::uint32_t value; };
constexpr Layout<BitField, 2, 1> kBitField(
    {field(1, offsetof(BitField, tag), &BitField::tag, "tag"),
     field(2, offsetof(BitField, value), &BitField::value, "value")}, {{Padding{1, 3}}});
static_assert(!reflectionMatches(kBitField));

struct alignas(8) Mixed { std::uint32_t number; float fraction; std::uint8_t end; };
// Deliberately name an unsupported member while the manual registration supplies the same width.
constexpr Layout<Mixed, 3, 1> kWrongType({field(1, offsetof(Mixed, number), &Mixed::number, "number"),
                                           field(2, offsetof(Mixed, fraction), &Mixed::number, "fraction"),
                                           field(3, offsetof(Mixed, end), &Mixed::end, "end")}, {{Padding{9, 7}}});
static_assert(!reflectionMatches(kWrongType));

}  // namespace
