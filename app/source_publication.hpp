#pragma once

#include "sub0canvas/event.hpp"

#include <cstddef>
#include <expected>
#include <filesystem>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>

namespace sub0canvas::app {

inline constexpr std::string_view kSourcePublication = "source.snapshot@1";
inline constexpr std::size_t kMaxSourceSnapshotBytes = 32 * 1024 * 1024;

/// The control subject that authorizes the selected scope's source versions.
[[nodiscard]] std::string sourcePublicationSubject(std::string_view scope);

/// Read a validated, scope-owned source publication record.
[[nodiscard]] std::optional<std::string> sourcePublicationId(const Event& event, std::string_view scope);

/// Capture a complete source bundle from an open file within the local source size bound.
[[nodiscard]] std::expected<std::string, std::string> readSourceSnapshotBundle(const std::filesystem::path& bundle);

/// Persist a validated source projection, then publish its ID in the scope's source segment.
[[nodiscard]] std::expected<std::string, std::string> publishSourceSnapshot(const std::filesystem::path& root,
    std::string_view scope, const std::filesystem::path& bundle);

/// Read a content-addressed body and verify that its bytes form a source-only projection.
[[nodiscard]] std::expected<std::string, std::string> readPublishedSourceSnapshot(const std::filesystem::path& bodies, std::string_view id);

struct SourcePublications
{
    std::string head;
    std::set<std::string, std::less<>> versions;

    /// Index the selected scope from a completed store cut in merge order.
    void rebuild(std::span<const Event> ordered, std::string_view scope);
};

}  // namespace sub0canvas::app
