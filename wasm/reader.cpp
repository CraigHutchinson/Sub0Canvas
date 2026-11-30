// One frame per Wasm instance. JavaScript owns handles to offsets in this instance's memory.
#include "sub0canvas/native_block_reader.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace {
std::vector<std::byte> bytes;
std::optional<sub0canvas::NativeBlockTable> table;
constexpr std::uint32_t kWindow = 128;
constexpr std::size_t kWords = 10;
std::array<std::uint32_t, kWindow * kWords> rows;
}

extern "C" {

void releaseFrame()
{
    table.reset();
    std::vector<std::byte>{}.swap(bytes);
}

std::byte* prepareFrame(std::uint32_t size)
{
    releaseFrame();
    if (size == 0 || size > sub0protocol::maxFrameBytes) return nullptr;
    bytes.resize(size);
    return bytes.data();
}

int openFrame()
{
    const auto result = sub0canvas::readNativeBlockTable(bytes);
    if (!result) {
        table.reset();
        return -1;
    }
    table = *result;
    return static_cast<int>(table->blockCount());
}

const std::uint32_t* readWindow(std::uint32_t first, std::uint32_t size)
{
    if (!table || first > table->blockCount() || size > kWindow || size > table->blockCount() - first) return nullptr;
    const auto* base = reinterpret_cast<const char*>(bytes.data());
    auto out = rows.begin();
    for (std::uint32_t i = 0; i < size; ++i) {
        const auto row = *table->block(first + i);
        for (const auto text : {row.id, row.path, row.name, row.signature}) {
            *out++ = static_cast<std::uint32_t>(text.data() - base);
            *out++ = static_cast<std::uint32_t>(text.size());
        }
        *out++ = static_cast<std::uint32_t>(row.first);
        *out++ = static_cast<std::uint32_t>(row.last);
    }
    return rows.data();
}

}  // extern "C"
