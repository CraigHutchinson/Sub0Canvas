#pragma once
// Scopes on disk (docs/sessions/capture-and-lifetime.md, CL3): scope `p/r1/a1` is the directory `<root>/p/r1/a1`, each `*.ndjson` file in it one writer's
// segment whose header states that scope, each subdirectory a nested scope. `<root>/.bodies` is not a scope (no scope part starts with a dot).
// The planning is `sub0canvas/scope_removal.hpp`'s. ScopeAccess coordinates writer admission and maintenance for this root.
#include "file_log.hpp"
#include "sub0canvas/scope_removal.hpp"
#include "sub0platform/file.hpp"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sub0canvas::app {

inline constexpr std::string_view kScopeMetadata = ".canvas-scopes";

/// A non-root scope name built from portable directory components.
[[nodiscard]] bool validScopeName(std::string_view scope);

/// True when `directory` is in an existing managed directory root.
[[nodiscard]] std::expected<bool, std::string> hasScopeRoot(const std::filesystem::path& directory);

/// Short root-wide admission lock. Open writers keep a per-segment lease, so
/// independent writers can still append concurrently after admission.
class ScopeAccess
{
public:
    [[nodiscard]] static std::expected<ScopeAccess, std::string> lock(const std::filesystem::path& root, bool create = false);
    [[nodiscard]] std::expected<FileLog, std::string> openWriter(std::string_view scope, std::string_view writer,
                                                               FileLogHeader header = {}) const;
    [[nodiscard]] std::expected<std::vector<sub0platform::FileLock>, std::string> holdWriters(std::string_view scope = {}) const;
    [[nodiscard]] std::expected<bool, std::string> closed(std::string_view scope) const;
    [[nodiscard]] std::expected<void, std::string> close(std::string_view scope) const;

private:
    ScopeAccess(std::filesystem::path root, sub0platform::FileLock lock) : root_(std::move(root)), lock_(std::move(lock)) {}
    std::filesystem::path root_;
    sub0platform::FileLock lock_;
};

/// A scope's segments (nested scopes included) with their events, and every other event under the root.
struct ScopeContents
{
    std::vector<ScopeSegment> segments;
    std::vector<Event> others;
    std::uint64_t head = 0;   ///< the highest lamport value seen anywhere
};

/// Reads every segment under `root`, with the errors `planRemoval` lists.
[[nodiscard]] std::expected<ScopeContents, std::string> readScope(const std::filesystem::path& root, std::string_view scope);

/// Receives the whole managed root. Appends can continue after two matching inventory reads have fixed the byte cut.
class LiveScopeEvents
{
public:
    explicit LiveScopeEvents(std::filesystem::path root) : root_(std::move(root)) {}

    /// On change, returns a full consistent cut. An unchanged inventory returns no events to rebuild.
    [[nodiscard]] std::expected<std::optional<std::vector<Event>>, std::string> refresh();
    /// Events from the requested scope and its descendants in the last completed cut.
    [[nodiscard]] std::vector<Event> scopedEvents(std::string_view scope) const;

private:
    struct Stamp
    {
        std::uintmax_t bytes;
        std::filesystem::file_time_type modified;
        bool operator==(const Stamp&) const = default;
    };
    using Inventory = std::map<std::filesystem::path, Stamp>;

    [[nodiscard]] std::expected<Inventory, std::string> inventory() const;

    std::filesystem::path root_;
    std::optional<Inventory> previous_;
    std::map<std::filesystem::path, std::shared_ptr<const std::vector<Event>>> segments_;
};

/// A dry run: reads every segment under `root` and says what removing `scope` would take or why not. Changes nothing. An error is something that cannot be
/// judged: a bad or root scope name, no such directory, an unreadable segment, a file in the scope that is not a segment of it.
[[nodiscard]] std::expected<RemovalPlan, std::string> planRemoval(const std::filesystem::path& root, std::string_view scope, Instant now);

/// Removes a sealed scope only while its root has no admitted writers. It records `scope.removed@1` in the parent first, reusing that record on retry.
/// A refused plan leaves the source segments and parent log intact.
[[nodiscard]] std::expected<RemovalPlan, std::string> removeScope(const std::filesystem::path& root, std::string_view scope, std::string_view reason,
                                                                  const WriterId& self, Instant now, std::string time);

}  // namespace sub0canvas::app
