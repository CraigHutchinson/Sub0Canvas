#pragma once
/// @file verify_reflection.hpp
/// C++26-only comparison of actual member layouts with the C++23 wire registration.

#include "sub0protocol/layout.hpp"

#include <cstdint>
#include <meta>
#include <vector>

namespace sub0protocol {

template<class T, std::size_t Fields, std::size_t Pads>
consteval bool reflectionMatches(const Layout<T, Fields, Pads>& layout)
{
    namespace meta = std::meta;
    const auto access = meta::access_context::unchecked();
    // The complete member list also exposes unnamed bit-fields.
    for (const auto member : meta::members_of(^^T, access))
        if (meta::is_bit_field(member)) return false;
    const auto members = meta::nonstatic_data_members_of(^^T, access);
    if (members.size() != Fields || !meta::bases_of(^^T, access).empty()) return false;

    // The wire's field types, through local aliases: `^^` cannot name `std::uint8_t` itself where the library brings it in by a using-declaration.
    using U8 = std::uint8_t;
    using U16 = std::uint16_t;
    using U32 = std::uint32_t;
    using U64 = std::uint64_t;

    const auto size = meta::size_of(^^T);
    auto fingerprint = mixLayout(mixLayout(mixLayout(mixLayout(layoutSeed, size), meta::alignment_of(^^T)), Fields), Pads);
    std::array<bool, sizeof(T)> occupied{};
    std::array<bool, Fields> registered{};

    // Preserve v1 registration order, even when field IDs do not follow declaration order.
    for (const auto& field : layout.fields()) {
        std::size_t i = 0;
        while (i < members.size() && (!meta::has_identifier(members[i]) || meta::identifier_of(members[i]) != field.name())) ++i;
        if (i == members.size() || registered[i]) return false;
        registered[i] = true;
        const auto member = members[i];
        const auto type = meta::dealias(meta::type_of(member));
        if (type != meta::dealias(^^U8) && type != meta::dealias(^^U16) && type != meta::dealias(^^U32) && type != meta::dealias(^^U64)) return false;
        const auto offset = meta::offset_of(member);
        const auto width = meta::size_of(member);
        if (offset.bits != 0 || offset.bytes < 0 || static_cast<std::size_t>(offset.bytes) != field.offset() || width != field.width())
            return false;
        for (std::size_t b = field.offset(); b < field.offset() + width; ++b) {
            if (occupied[b]) return false;
            occupied[b] = true;
        }
        fingerprint = mixLayout(mixLayout(mixLayout(fingerprint, field.id()), static_cast<std::size_t>(offset.bytes)), width);
    }

    std::size_t gap = 0;
    for (std::size_t i = 0; i < occupied.size();) {
        if (occupied[i]) { ++i; continue; }
        const auto start = i;
        while (i < occupied.size() && !occupied[i]) ++i;
        const auto width = i - start;
        if (gap == Pads || layout.padding()[gap].offset != start || layout.padding()[gap].width != width) return false;
        ++gap;
        fingerprint = mixLayout(mixLayout(fingerprint, start), width);
    }
    return gap == Pads && fingerprint == layout.fingerprint();
}

}  // namespace sub0protocol
