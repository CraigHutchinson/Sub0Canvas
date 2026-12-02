#pragma once
/// @file body_store.hpp
/// Where the large payloads of events live: each stored once and named by its content id, so a log refers to a body instead of repeating it
/// (docs/sessions/capture-and-lifetime.md, L3 and CL2). The seam is pure; a directory implementation is the application's (`app/file_body_store.hpp`).
/// Nothing removes a body here: removal and sweeping are CL3.

#include <cstddef>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace sub0canvas {

class BodyStore
{
public:
    virtual ~BodyStore() = default;
    /// Keeps `body`, unless it is held already, and gives its `contentId`. The error says why it could not be kept.
    [[nodiscard]] virtual std::expected<std::string, std::string> put(std::string_view body) = 0;
    /// The body named `id`, byte for byte; none when it is not held, when what is held no longer has that id, or when `id` is not a content id.
    [[nodiscard]] virtual std::optional<std::string> get(std::string_view id) const = 0;
};

/// Bodies held in memory.
class MemoryBodyStore final : public BodyStore
{
public:
    [[nodiscard]] std::expected<std::string, std::string> put(std::string_view body) override;
    [[nodiscard]] std::optional<std::string> get(std::string_view id) const override;
    /// How many distinct bodies are held.
    [[nodiscard]] std::size_t size() const { return bodies_.size(); }

private:
    std::map<std::string, std::string, std::less<>> bodies_;   ///< content id to body
};

}  // namespace sub0canvas
