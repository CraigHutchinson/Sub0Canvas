#pragma once
// One bounded piece of a UTF-8 text for a `file` answer (docs/QUERY.md sections 2 and 10), shared by every `query-1` source. Internal.
#include <algorithm>
#include <cstddef>
#include <string_view>

namespace sub0canvas::chunk {

/// True when `offset` is inside a character.
[[nodiscard]] inline bool splitsCharacter(std::string_view text, std::size_t offset)
{
    return offset < text.size() && (static_cast<unsigned char>(text[offset]) & 0xC0) == 0x80;
}

/// Where the piece from `offset` of at most `most` bytes ends: never inside a character, and past `offset` while text is left, so a reader always advances.
[[nodiscard]] inline std::size_t end(std::string_view text, std::size_t offset, std::size_t most)
{
    if (offset >= text.size()) return text.size();
    std::size_t at = offset + std::min(text.size() - offset, most);
    while (at > offset && splitsCharacter(text, at)) --at;
    if (at == offset) {   // one character longer than the bound: send it whole
        at = std::min(text.size(), offset + 1);
        while (splitsCharacter(text, at)) ++at;
    }
    return at;
}

}  // namespace sub0canvas::chunk
