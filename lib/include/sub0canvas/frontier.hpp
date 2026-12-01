#pragma once
/// @file frontier.hpp
/// `frontier-1`: what a reader has seen, as the highest lamport value per writer (Sub0Fabric docs/CONTRACTS.md section 4, clauses C1 to C5). The contract is
/// Fabric's; the library's core links no Fabric code, so it implements the text form here and proves it with the shared vectors (conformance/frontier-1.json,
/// test_fabric_contract). It is sound only under W2: a writer's lamport strictly increases across every store it writes. Pure.
#include "sub0canvas/event.hpp"

#include <cstdint>
#include <expected>
#include <map>
#include <string>
#include <string_view>

namespace sub0canvas {

class Frontier
{
public:
    /// The highest lamport value of `writer` seen; 0 for a writer never seen.
    [[nodiscard]] std::uint64_t seen(const WriterId& writer) const;
    /// True when `e` has been seen. An event without a lamport value (0) is never covered.
    [[nodiscard]] bool covers(const Event& e) const { return e.lamport != 0 && e.lamport <= seen(e.writer); }
    /// Raise `writer` to at least `lamport` (0 changes nothing).
    void raise(const WriterId& writer, std::uint64_t lamport);
    /// Per writer, the higher value (C2: commutative, associative, idempotent).
    void join(const Frontier& other);
    /// Every writer with a value, ordered by writer.
    [[nodiscard]] const std::map<WriterId, std::uint64_t>& writers() const noexcept { return writers_; }
    [[nodiscard]] bool empty() const noexcept { return writers_.empty(); }

    /// `{"format":"frontier-1","writers":[{"namespace":..,"writer":..,"lamport":N},...]}`, ordered by writer so equal frontiers give equal bytes.
    [[nodiscard]] std::string toJson() const;
    /// Reads a `frontier-1` text (a writer listed twice keeps the higher value). The error names the first problem.
    [[nodiscard]] static std::expected<Frontier, std::string> fromJson(std::string_view text);

    bool operator==(const Frontier&) const = default;

private:
    std::map<WriterId, std::uint64_t> writers_;
};

}  // namespace sub0canvas
