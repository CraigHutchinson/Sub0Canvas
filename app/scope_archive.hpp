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
#include <vector>

namespace sub0canvas::app {

/// Marks every segment of `scope` (nested scopes included) sealed: the header is rewritten, the event lines are kept byte for byte (a torn tail is dropped).
/// Returns how many were not sealed before. A live writer anywhere in the scope refuses sealing without changing it.
/// Successful sealing closes the scope and its descendants to later writer admission.
[[nodiscard]] std::expected<std::size_t, std::string> sealScope(const std::filesystem::path& root, std::string_view scope);

/// Copies the sealed `scope` into the new directory `destination`: built at `<destination>.tmp`, read back, then renamed. `bodies` are the ids to take from
/// `source` (no event kind names a body yet, so the caller says). Errors, leaving no `destination`: an unsealed segment, a body not held, an existing
/// `destination`, anything `planRemoval` cannot judge.
[[nodiscard]] std::expected<void, std::string> archiveScope(const std::filesystem::path& root, std::string_view scope, const std::filesystem::path& destination,
                                                            std::span<const std::string> bodies, const BodyStore& source);

/// Every event of an archive, after checking each file the manifest names against its id and size.
[[nodiscard]] std::expected<std::vector<Event>, std::string> readArchive(const std::filesystem::path& archive);

}  // namespace sub0canvas::app
