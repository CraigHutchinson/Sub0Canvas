#pragma once
/// @file layout.hpp
/// Explicit record metadata, adapted from Sub0Pub's layout fingerprints (MIT, see protocol/LICENSE).

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>

namespace sub0protocol {

template<class T>
concept RecordInteger = std::same_as<T, std::uint8_t> || std::same_as<T, std::uint16_t>
    || std::same_as<T, std::uint32_t> || std::same_as<T, std::uint64_t>;

/// A named field of a particular record. Version 1 uses only unsigned fixed-width integers.
template<class Record>
class Field
{
public:
    template<RecordInteger T>
    consteval Field(std::uint32_t id, std::size_t offset, T Record::*, std::string_view name = {}) : id_(id), offset_(offset), width_(sizeof(T)), name_(name) {}

    [[nodiscard]] constexpr std::uint32_t id() const { return id_; }
    [[nodiscard]] constexpr std::size_t offset() const { return offset_; }
    [[nodiscard]] constexpr std::size_t width() const { return width_; }
    [[nodiscard]] constexpr std::string_view name() const { return name_; }

private:
    std::uint32_t id_;
    std::size_t offset_;
    std::size_t width_;
    std::string_view name_;
};

template<class Record, RecordInteger T>
consteval Field<Record> field(std::uint32_t id, std::size_t offset, T Record::* member, std::string_view name = {})
{
    return {id, offset, member, name};
}

struct Padding {
    std::size_t offset;
    std::size_t width;
};

/// Mix eight little-endian bytes into a stable 64-bit FNV-1a layout fingerprint.
constexpr std::uint64_t mixLayout(std::uint64_t hash, std::uint64_t value)
{
    for (unsigned i = 0; i < 8; ++i) {
        hash = (hash ^ (value & 0xff)) * 1099511628211ULL;
        value >>= 8;
    }
    return hash;
}

inline constexpr std::uint64_t layoutSeed = 14695981039346656037ULL;

/// A checked byte layout. Offsets come from offsetof on the named, fixed-width fields of T.
template<class T, std::size_t Fields, std::size_t Pads = 0>
class Layout
{
    static_assert(std::is_aggregate_v<T> && std::is_standard_layout_v<T> && std::is_trivially_copyable_v<T> && !std::is_union_v<T>);
    static_assert(Pads != 0 || std::has_unique_object_representations_v<T>);

public:
    consteval Layout(std::array<Field<T>, Fields> fields, std::array<Padding, Pads> padding = {})
        : fields_(fields), padding_(padding)
    {
        std::array<bool, sizeof(T)> covered{};
        const auto mark = [&](std::size_t offset, std::size_t width) {
            if (width == 0 || offset > sizeof(T) || width > sizeof(T) - offset) throw "invalid record byte range";
            for (std::size_t i = offset; i < offset + width; ++i) {
                if (covered[i]) throw "overlapping record byte ranges";
                covered[i] = true;
            }
        };
        fingerprint_ = mixLayout(mixLayout(mixLayout(mixLayout(layoutSeed, sizeof(T)), alignof(T)), Fields), Pads);
        for (std::size_t i = 0; i < Fields; ++i) {
            const auto f = fields_[i];
            if (f.id() == 0) throw "invalid record field id";
            for (std::size_t j = 0; j < i; ++j)
                if (fields_[j].id() == f.id()) throw "duplicate record field id";
            mark(f.offset(), f.width());
            fingerprint_ = mixLayout(mixLayout(mixLayout(fingerprint_, f.id()), f.offset()), f.width());
        }
        for (const auto p : padding_) {
            mark(p.offset, p.width);
            fingerprint_ = mixLayout(mixLayout(fingerprint_, p.offset), p.width);
        }
        for (const bool byte : covered)
            if (!byte) throw "unregistered record byte";
    }

    [[nodiscard]] constexpr std::uint64_t fingerprint() const { return fingerprint_; }

    /// Metadata for compile-time checks. Field names are verifier inputs and are not hashed.
    [[nodiscard]] constexpr const auto& fields() const { return fields_; }
    [[nodiscard]] constexpr const auto& padding() const { return padding_; }

    /// Encode one record. Implicit padding never reads bytes from the source object.
    void write(std::span<std::byte, sizeof(T)> out, const T& value) const
    {
        if constexpr (Pads == 0) {
            std::memcpy(out.data(), &value, sizeof(T));
        } else {
            std::memset(out.data(), 0, out.size());
            const auto* source = reinterpret_cast<const std::byte*>(&value);
            for (const auto f : fields_)
                std::memcpy(out.data() + f.offset(), source + f.offset(), f.width());
        }
    }

    /// Check canonical padding before loading an input record.
    [[nodiscard]] bool paddingIsZero(std::span<const std::byte, sizeof(T)> bytes) const
    {
        for (const auto p : padding_)
            for (const auto byte : bytes.subspan(p.offset, p.width))
                if (byte != std::byte{}) return false;
        return true;
    }

    /// Read an unaligned record after checking that its padding is canonical.
    [[nodiscard]] std::optional<T> read(std::span<const std::byte, sizeof(T)> bytes) const
    {
        if (!paddingIsZero(bytes)) return std::nullopt;
        return load(bytes);
    }

    /// Load an already validated record from a possibly unaligned address.
    [[nodiscard]] T load(std::span<const std::byte, sizeof(T)> bytes) const
    {
        T value;
        std::memcpy(&value, bytes.data(), sizeof(T));
        return value;
    }

private:
    std::array<Field<T>, Fields> fields_;
    std::array<Padding, Pads> padding_;
    std::uint64_t fingerprint_{};
};

}  // namespace sub0protocol
