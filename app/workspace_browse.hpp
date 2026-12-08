#pragma once

#include "browse_session.hpp"

#include <compare>
#include <cstdint>
#include <map>
#include <set>
#include <span>

namespace sub0canvas::io {

struct WorkspaceMountId
{
    std::string workspace, mount;
    auto operator<=>(const WorkspaceMountId&) const = default;
};

struct WorkspacePath
{
    WorkspaceMountId mount;
    std::string path;
    auto operator<=>(const WorkspacePath&) const = default;
};

/// A visible dependency declaration and its optional resolution to an allowlisted mount.
struct WorkspaceDependency
{
    std::string name, declarationPath, requestedRef;
    int first, last;
    std::optional<WorkspaceMountId> target;
    bool localOverride = false;
    bool operator==(const WorkspaceDependency&) const = default;
};

/// The caller supplies visible mounts in display order and independently pinned browse sessions.
struct WorkspaceMount
{
    std::string id, label, repository, revision;
    BrowseSession* source = nullptr;
    std::vector<WorkspaceDependency> dependencies{};
};

struct WorkspaceRoot
{
    std::string id, label;
    std::vector<WorkspaceMount> mounts;
};

struct WorkspaceOpen
{
    std::map<WorkspacePath, std::uint64_t> folders;  ///< An empty relative path opens the mount root.
    std::set<WorkspacePath> files;                  ///< File reads require all ancestors to be listed.
};

enum class WorkspaceRowKind { workspace, mount, dependency, folder, file, block };

/// Structured row identity. Only block rows carry file-local line coordinates.
struct WorkspaceRowId
{
    WorkspaceRowKind kind;
    WorkspacePath location;
    std::string name{};  ///< Dependency name plus declaration location, or block label.
    int first = 0, last = 0;
    bool operator==(const WorkspaceRowId&) const = default;
};

struct WorkspaceRow
{
    WorkspaceRowId id;
    std::optional<std::size_t> parent;   ///< Parent index in this projection. Its row supplies the stable ID.
    std::string label, revision;
    std::optional<WorkspaceDependency> dependency{};
    std::optional<std::uint64_t> next{};
    std::optional<BrowseFileStatus> fileStatus{};
    std::string text{};
    bool unavailable = false;
    std::string repository{};  ///< Logical identity carried by mount rows.
    bool operator==(const WorkspaceRow&) const = default;
};

/// Produce one ordered row set for a flat view and for a tree built from parent indices.
/// Validate root, mount and repository IDs before reading sources.
[[nodiscard]] std::expected<std::vector<WorkspaceRow>, std::string_view> browseWorkspace(std::span<const WorkspaceRoot> roots, const WorkspaceOpen& open);

/// Resolve a bare path only when one visible file matches. An error carries the qualified candidates in view order.
[[nodiscard]] std::expected<WorkspacePath, std::vector<WorkspacePath>> resolveWorkspaceFile(std::span<const WorkspaceRow> rows,
                                                                                          std::string_view relativePath);

}  // namespace sub0canvas::io
