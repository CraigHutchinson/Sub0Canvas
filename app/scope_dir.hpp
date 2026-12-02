#pragma once
// Scopes on disk (docs/sessions/capture-and-lifetime.md, CL3): scope `p/r1/a1` is the directory `<root>/p/r1/a1`, each `*.ndjson` file in it one writer's
// segment whose header states that scope, each subdirectory a nested scope. `<root>/.bodies` is not a scope (no scope part starts with a dot).
// The planning is `sub0canvas/scope_removal.hpp`'s; this reads, records and deletes. Nothing stops a writer that is still writing: close the scope first.
#include "sub0canvas/scope_removal.hpp"

#include <expected>
#include <filesystem>
#include <string>

namespace sub0canvas::app {

/// A dry run: reads every segment under `root` and says what removing `scope` would take or why not. Changes nothing. An error is something that cannot be
/// judged: a bad or root scope name, no such directory, an unreadable segment, a file in the scope that is not a segment of it.
[[nodiscard]] std::expected<RemovalPlan, std::string> planRemoval(const std::filesystem::path& root, std::string_view scope, Instant now);

/// Plans, and when allowed appends `scope.removed@1` to `<parent>/<self.writer>.ndjson` and then deletes the scope's directory: an interruption can leave a
/// record with files still there (run it again), never files gone without a record. A refused plan is returned with nothing changed.
[[nodiscard]] std::expected<RemovalPlan, std::string> removeScope(const std::filesystem::path& root, std::string_view scope, std::string_view reason,
                                                                  const WriterId& self, Instant now, std::string time);

}  // namespace sub0canvas::app
