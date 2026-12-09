#include "sub0canvas/native_block_table.hpp"
#include "sub0protocol/layout.hpp"
#include "sub0platform/testing/check.hpp"

#include <algorithm>
#include <cstdint>
#include <fstream>

using namespace sub0canvas;
using namespace sub0protocol;

namespace {

struct alignas(8) Padded { std::uint8_t tag; std::uint32_t value; };
struct alignas(8) Other { std::uint32_t value; std::uint8_t tag; };
constexpr Layout<Padded, 2, 1> kPadded({field(1, offsetof(Padded, tag), &Padded::tag),
                                          field(2, offsetof(Padded, value), &Padded::value)}, {{Padding{1, 3}}});
constexpr Layout<Other, 2, 1> kOther({field(1, offsetof(Other, tag), &Other::tag),
                                        field(2, offsetof(Other, value), &Other::value)}, {{Padding{5, 3}}});
static_assert(kPadded.fingerprint() != kOther.fingerprint());

template<class T>
bool hasError(const std::expected<T, Error>& result, Error error)
{
    return !result && result.error() == error;
}

void checkPadding()
{
    Padded a{9, 84};
    Padded b{9, 84};
    std::memset(reinterpret_cast<std::byte*>(&a) + 1, 0x15, 3);
    std::memset(reinterpret_cast<std::byte*>(&b) + 1, 0xb4, 3);
    std::array<std::byte, headerBytes + sizeof(Padded) + 1> storage{};
    auto frame = std::span{storage}.subspan<1>();
    auto record = frame.last<sizeof(Padded)>();
    const Message message{2, 1, kPadded.fingerprint()};
    CHECK(writeHeader(frame.first<headerBytes>(), message, record.size()));
    kPadded.write(record, a);
    std::array<std::byte, sizeof(Padded)> second{};
    kPadded.write(second, b);
    CHECK(std::ranges::equal(record, second));
    CHECK(record[1] == std::byte{} && record[2] == std::byte{} && record[3] == std::byte{});
    const auto typed = kPadded.read(record);
    CHECK(typed && typed->tag == 9 && typed->value == 84);
    CHECK(readFrame(frame, message));
    CHECK(hasError(readFrame(frame, {2, 1, kOther.fingerprint()}), Error::incompatibleLayout));
    record[2] = std::byte{1};
    CHECK(!kPadded.read(record));
    CHECK(hasError(writeHeader(frame.first<headerBytes>(), message, maxFrameBytes), Error::tooLarge));
}

void put32(std::vector<std::byte>& bytes, std::size_t offset, std::uint32_t n)
{
    for (std::size_t i = 0; i < 4; ++i) {
        bytes[offset + i] = static_cast<std::byte>(n & 0xffU);
        n >>= 8;
    }
}

// The same test peer is compiled with both language modes. Use a deterministic frame that exercises each record type.
int exchange(std::string_view action, const char* path)
{
    Replayed fixture;
    fixture.revision = "indexed";
    fixture.ordinal = 2;
    fixture.historyCut = true;
    fixture.unknown.push_back({"missing", "z.cpp"});
    fixture.index.update("a.cpp", "int a() { return 1; }\nint b() { return 2; }\n");
    const auto expected = writeNativeBlockTable("requested", fixture);
    if (!expected) return 1;
    const auto count = static_cast<std::streamsize>(expected->size());
    if (action == "--write") {
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(expected->data()), count);
        out.close();
        return !out;
    }
    if (action != "--read") return 2;
    std::ifstream in(path, std::ios::binary);
    std::vector<std::byte> bytes(expected->size());
    if (!in.read(reinterpret_cast<char*>(bytes.data()), count) || in.peek() != std::char_traits<char>::eof() || bytes != *expected)
        return 1;
    const auto table = readNativeBlockTable(bytes);
    return !table || table->blockCount() != 2 || table->unknownCount() != 1 || table->requestedRevision() != "requested";
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc == 3) return exchange(argv[1], argv[2]);
    if (argc != 1) return 2;
    if (!nativeSupported) {
        CHECK(hasError(writeNativeBlockTable("tip", Replayed{}), Error::unsupportedPlatform));
        CHECK(hasError(readNativeBlockTable({}), Error::unsupportedPlatform));
        return gFailures != 0;
    }
    checkPadding();
    Replayed state;
    state.revision = "indexed";
    auto empty = writeNativeBlockTable("", state);
    CHECK(empty);
    if (!empty) return 1;
    auto emptyTable = readNativeBlockTable(*empty);
    CHECK(emptyTable && emptyTable->blockCount() == 0 && emptyTable->unknownCount() == 0 && emptyTable->requestedRevision().empty());
    if (!emptyTable) return 1;
    CHECK(!emptyTable->block(0) && !emptyTable->unknown(0));

    state.ordinal = 2;
    state.historyCut = true;
    state.unknown.push_back({"missing", "z.cpp"});
    state.index.update("a.cpp", "int a() { return 1; }\nint b() { return 2; }\n");
    state.index.update("c.cpp", "int c() { return 3; }\n");
    const auto bytes = writeNativeBlockTable("requested", state);
    CHECK(bytes);
    if (!bytes) return 1;
    CHECK(bytes == writeNativeBlockTable("requested", state));
    const auto old = writeBlockTable("requested", state);
    CHECK(old);
    if (!old) return 1;
    const auto oldTable = readBlockTable(*old);
    CHECK(oldTable);
    if (!oldTable) return 1;
    std::vector<std::byte> unaligned(bytes->size() + 1);
    std::ranges::copy(*bytes, unaligned.begin() + 1);
    const auto table = readNativeBlockTable(std::span{unaligned}.subspan(1));
    CHECK(table && table->requestedRevision() == oldTable->requestedRevision && table->indexedRevision() == oldTable->indexedRevision);
    if (!table) return 1;
    CHECK(table->ordinal() == 2 && table->historyCut());
    CHECK(table->unknownCount() == 1 && table->unknown(0) == oldTable->unknown[0]);
    CHECK(table->blockCount() == 3);
    for (std::size_t i = 0; i < table->blockCount(); ++i) {
        const auto b = table->block(i);
        const auto& expected = oldTable->blocks.at(i);
        CHECK(b && b->id == expected.id && b->path == expected.path && b->name == expected.name && b->signature == expected.signature);
        CHECK(b && b->first == expected.first && b->last == expected.last);
    }
    const auto first = table->block(0), second = table->block(1);
    CHECK(first && second && first->path.data() == second->path.data());
    CHECK(!table->block(3) && !table->unknown(1));

    for (std::size_t i = 0; i < bytes->size(); ++i)
        CHECK(hasError(readNativeBlockTable(std::span{*bytes}.first(i)), Error::truncated));
    auto trailing = *bytes;
    trailing.push_back(std::byte{});
    CHECK(hasError(readNativeBlockTable(trailing), Error::trailingBytes));
    const auto checkWord = [&](std::size_t offset, std::uint32_t value, Error expected) {
        auto corrupt = *bytes;
        put32(corrupt, offset, value);
        const auto read = readNativeBlockTable(corrupt);
        CHECK(!read && read.error() == expected);
    };
    checkWord(0, 0, Error::invalidMagic);
    checkWord(8, 2, Error::unsupportedVersion);
    checkWord(10, 0, Error::wrongMessage);
    checkWord(12, 0, Error::wrongMessage);
    checkWord(14, 1, Error::invalidHeader);
    checkWord(16, static_cast<std::uint32_t>(maxFrameBytes), Error::tooLarge);
    checkWord(24, 0, Error::incompatibleLayout);
    constexpr std::size_t firstRow = headerBytes + 36 + 16;
    for (const auto offset : {headerBytes, headerBytes + 16, headerBytes + 20, headerBytes + 24, headerBytes + 28, headerBytes + 32,
                              headerBytes + 36, firstRow, firstRow + 4, firstRow + 36})
        checkWord(offset, UINT32_MAX, Error::invalidPayload);
    checkWord(firstRow + 12, 0, Error::invalidPayload);
    checkWord(firstRow + 32, 0, Error::invalidPayload);
    checkWord(firstRow + 32, 5, Error::invalidPayload);

    Replayed large;
    std::string source;
    for (int i = 0; i < 4'800; ++i) source += "int row" + std::to_string(i) + "() { return " + std::to_string(i) + "; }\n";
    large.index.update("large.cpp", source);
    const auto many = writeNativeBlockTable("large", large);
    CHECK(many);
    if (!many) return 1;
    const auto manyTable = readNativeBlockTable(*many);
    CHECK(manyTable && manyTable->blockCount() == 4'800);
    const auto last = manyTable ? manyTable->block(4'799) : std::nullopt;
    CHECK(last && last->name == "row4799");
    return gFailures != 0;
}
