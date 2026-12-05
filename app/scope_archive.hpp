#pragma once
// Sealing and post-run archiving (docs/sessions/capture-and-lifetime.md, CL5). An archive is a directory: the scope's segments at their paths under the root,
// `parent.ndjson` with the events of enclosing and other scopes on its subjects, the bodies asked for in `.bodies/`, and `manifest.json` (`canvas-archive-1`)
// naming every file with its content id and size. No compression and no new dependency. Removing the live copy is `removeScope`'s job.
#include "sub0canvas/body_store.hpp"
#include "sub0canvas/event.hpp"

#include <cstddef>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas::app {

/// Marks every segment of `scope` (nested scopes included) sealed: the header is rewritten, the event lines are kept byte for byte (a torn tail is dropped).
/// Returns how many were not sealed before. A live writer anywhere in the scope refuses sealing without changing it.
/// Successful sealing closes the scope and its descendants to later writer admission.
[[nodiscard]] std::expected<std::size_t, std::string> sealScope(const std::filesystem::path& root, std::string_view scope);

/// Validates a layered document bundle and projects only source fields for a scope provider.
[[nodiscard]] std::expected<std::string, std::string> sourceSnapshot(std::string_view bundle);

/// Copies the sealed scope into a new directory outside managed scope roots. Flushes and verifies unique sibling staging before publication.
/// Copies bodies named by source publications in the sealed scopes and any additional body ids supplied by the caller.
/// If the final directory sync fails, the verified archive stays published.
[[nodiscard]] std::expected<void, std::string> archiveScope(const std::filesystem::path& root, std::string_view scope, const std::filesystem::path& destination,
                                                            std::span<const std::string> bodies, const BodyStore& source, std::string_view snapshot = {});

/// One verified publication. Its content identity covers the source snapshot and every event segment.
struct VerifiedScopeArchive
{
    std::vector<Event> events;
    std::vector<bool> ownedEvents;   ///< aligned with events; false for related events copied from outside the archive scope
    [[nodiscard]] std::vector<Event> scopedEvents() const;
    std::string snapshot;
    std::string publication;
    std::string scope;
};

/// Verify the whole archive and retain its source snapshot when one was published.
[[nodiscard]] std::expected<VerifiedScopeArchive, std::string> readScopeArchive(const std::filesystem::path& archive);

/// Replays the archive after verifying its inventory, digests, body names and sealed scope segments.
[[nodiscard]] std::expected<std::vector<Event>, std::string> readArchive(const std::filesystem::path& archive);

}  // namespace sub0canvas::app
