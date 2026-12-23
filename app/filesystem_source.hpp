#pragma once

#include "sub0canvas/source.hpp"

#include <cstdint>
#include <filesystem>

namespace sub0canvas::app {

/// What is at a path, without its bytes.
struct FileStat
{
    Presence presence = Presence::unknown;
    std::uintmax_t size = 0;        ///< of a present file
    std::int64_t modified = 0;      ///< of a present file: its time of last change, in the filesystem clock's own units
};

/// The first link at or under `directory`, if it holds one (or is one). For a folder of the program's own state inside a directory someone else may have
/// filled, such as a clone: a link there would take what is written out of it.
[[nodiscard]] std::optional<std::filesystem::path> linkIn(const std::filesystem::path& directory);

/// A read-only live directory with the single revision worktree. Repo paths use forward slashes.
class FileSystemSource final : public DocumentSource
{
public:
    explicit FileSystemSource(const std::filesystem::path& root);

    /// The `Presence` that `read` would report, with a present file's size and time.
    [[nodiscard]] FileStat stat(std::string_view path) const;

    [[nodiscard]] History history(const std::string& to, const Scope& scope, std::size_t limit) const override;
    [[nodiscard]] std::optional<std::vector<PathChange>> changes(const std::string&, const std::string&) const override;
    [[nodiscard]] std::vector<FileText> read(const std::vector<FileRef>& refs) const override;
    [[nodiscard]] Listing list(const std::string& revision, const Scope& scope) const override;
    [[nodiscard]] std::optional<std::string> resolve(const std::string& name) const override;

private:
    /// Reject rooted paths, parent steps, and symlink traversal inside the source.
    [[nodiscard]] std::optional<std::filesystem::path> pathOf(std::string_view relative) const;
    [[nodiscard]] FileText readOne(const FileRef& ref) const;

    std::filesystem::path root_;
};

}  // namespace sub0canvas::app
