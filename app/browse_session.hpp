#pragma once

#include "sub0canvas/block_index.hpp"
#include "fold_tool.hpp"
#include "git_source.hpp"
#include "worktree_tip.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sub0canvas::io {

using app::GitAccess;

enum class BrowseError { openUnavailable, invalidPath, folderUnavailable, cursorPastFolder };
enum class BrowseFileStatus { text, binary, oversized, unavailable };
enum class BrowseOrder { name, foldersFirst };

/// One immediate child of a repository folder.
struct BrowseEntry {
    std::string name;
    bool folder;
    std::string oid{};   ///< the Git object id; for a file, its content id
};

/// A page of children. The continuation cursor uses the same folder, revision and order.
struct BrowsePage {
    std::vector<BrowseEntry> entries;
    std::optional<std::uint64_t> next;
};

/// A browse target with one-based, inclusive source lines. View-only commands use a file-and-span fold id, distinct from block identity.
struct BrowseBlock {
    std::string id, name, signature;
    int first, last;
    std::string reference{};   ///< what to paste into a chat to point at this block, at the session's revision (`blockReference`)
};

/// A pinned file result. Text and blocks are populated only for supported text files.
struct BrowseFile {
    std::string path;
    BrowseFileStatus status = BrowseFileStatus::unavailable;
    std::size_t bytes = 0;
    std::string text;
    std::vector<BrowseBlock> blocks;
    std::string language, support;   ///< of a text file that no tree-sitter grammar reads: `support` is "legacy" or "none", else empty
    std::string textId{};            ///< the content id of the bytes read; empty when they were not
};

/// Questions put to git, file lookups and materialized directory entries for the current session.
struct BrowseStats {
    std::size_t gitCommands, oidReads, pathReads, entriesListed;
};

/// Read-only access to a local Git revision, or to the working tree on top of it. Call a session from one thread at a time. Results own their data.
class BrowseSession
{
public:
    /// Resolve the revision once. The revision `worktree` opens the working tree as it is, with `HEAD` under it (`app::WorktreeTip`): it is read again at
    /// each `refresh`. An explicitly selected libgit2 backend must be available.
    [[nodiscard]] static std::expected<BrowseSession, BrowseError> open(std::string repo, const std::string& revision,
                                                                       GitAccess access = GitAccess::cli);
    BrowseSession(const BrowseSession&) = delete;
    BrowseSession& operator=(const BrowseSession&) = delete;
    BrowseSession(BrowseSession&&) = default;
    BrowseSession& operator=(BrowseSession&&) = default;

    /// The resolved commit (of a working tree: its `HEAD`). The view is valid until the next `refresh`.
    [[nodiscard]] std::string_view revision() const { return revision_; }
    /// The tree this session reads, and the revision to ask it for: the commit, or the working tree. Valid while the session lives.
    [[nodiscard]] ShownSource documents() const;
    [[nodiscard]] std::string documentsRevision() const;
    /// Whether this session reads a working tree.
    [[nodiscard]] bool worktree() const { return static_cast<bool>(tip_); }
    /// Where the text at `path` comes from: the commit, or `worktree` when it is not what the commit holds.
    [[nodiscard]] std::string_view revisionOf(std::string_view path) const;
    /// Takes the working tree as it is now, reading first about `path` (a file or folder; empty: the whole tree). A commit's session is unchanged. False:
    /// the working tree cannot be read.
    [[nodiscard]] bool refresh(std::string_view path = {});
    /// The content id of the bytes `file` would read for a listed entry: of a working tree, those on disk now.
    [[nodiscard]] std::string textIdOf(std::string_view path, const app::GitEntry& entry) const;
    /// Check repository-relative path syntax. The empty path denotes the root folder.
    [[nodiscard]] static bool validPath(std::string_view path);
    /// The largest file whose text and outline are returned.
    static constexpr std::size_t kMaxFileBytes = app::kMaxShownBytes;
    /// Every child of a folder, by name. The view is valid until the next call on this session.
    [[nodiscard]] std::expected<std::span<const app::GitEntry>, BrowseError> entries(std::string_view path);
    /// The file or folder at `path`, nullopt when there is none. Of a working tree it asks about this path alone.
    [[nodiscard]] std::expected<std::optional<app::GitEntry>, BrowseError> entry(std::string_view path);
    /// `file`, for a caller that already holds the path's blob id from `entries`.
    [[nodiscard]] BrowseFile fileAt(std::string_view path, const std::string& oid);
    /// Return up to 128 children. Use zero to start, and keep the same order for later pages.
    [[nodiscard]] std::expected<BrowsePage, BrowseError> tree(std::string_view path, std::uint64_t cursor = 0,
                                                             BrowseOrder order = BrowseOrder::name);
    /// Read a file and its outline. Binary and oversized files report their size without returning a preview.
    [[nodiscard]] std::expected<BrowseFile, BrowseError> file(std::string_view path);
    /// Counters for tracing the work performed by this session.
    [[nodiscard]] BrowseStats stats() const;

private:
    struct Folder
    {
        std::string path;
        std::vector<app::GitEntry> entries;
        std::optional<std::vector<std::size_t>> folderOrder{};   ///< Empty vector means entries already satisfy folder-first order.
    };

    BrowseSession(app::GitSource source, std::string revision);
    [[nodiscard]] Folder* cachedFolder(std::string_view path);
    [[nodiscard]] BrowseFile outlined(std::string_view path, FileText text, std::string_view knownId = {}) const;
    /// `outlined` of a blob git was asked for within `kMaxFileBytes`.
    [[nodiscard]] BrowseFile committed(std::string_view path, app::BoundedText read) const;

    void readIdentity();

    app::GitSource source_;
    std::unique_ptr<app::WorktreeTip> tip_;
    std::string revision_;
    IdentityPolicy identity_;   ///< committed at the revision shown (of a working tree: the file there)
    std::list<Folder> folders_;
    std::size_t oidReads_ = 0, pathReads_ = 0, entriesListed_ = 0;
};

}  // namespace sub0canvas::io
