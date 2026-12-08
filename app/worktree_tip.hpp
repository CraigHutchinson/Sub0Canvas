#pragma once
// A working tree as the tip of its repository's history (docs/GIT_SOURCE.md "The worktree view"): the commits of `HEAD`, and what is not committed as one
// more revision, `worktree` (kWorktreeRevision), whose parent is `HEAD`. What is here is what `git status` reports: tracked changes, and untracked files
// that are not ignored; an ignored file is not part of it. Texts are the bytes on disk.
#include "filesystem_source.hpp"
#include "git_source.hpp"

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas::app {

/// What a working tree holds that `HEAD` does not: by path from its top directory, `added`, `modified` or `deleted` (a rename is a deletion and an
/// addition).
using WorktreeChanges = std::map<std::string, ChangeKind, std::less<>>;

/// The largest file whose text is shown. Browsing reads nothing larger from a working tree, which may hold anything.
inline constexpr std::size_t kMaxShownBytes = std::size_t{256} << 10;

/// The changes of the working tree whose top directory is `root`, asked of git in `repo` (a directory in it) and narrowed by `pathspec` (`pathspecArgs`).
[[nodiscard]] std::optional<WorktreeChanges> worktreeChanges(const std::string& repo, const std::string& root, const std::vector<std::string>& pathspec = {});

/// Call it from one thread at a time. A question reads the status of the file or folder it names, with `HEAD`, and keeps it until `refresh`: one about a
/// file costs the same however large the tree is.
class WorktreeTip final : public DocumentSource
{
public:
    /// nullopt: not a working tree (a bare repository), no commit yet, or the Git access asked for is not available.
    [[nodiscard]] static std::unique_ptr<WorktreeTip> open(const std::string& repo, GitAccess access = GitAccess::cli);

    /// Forgets the status, then reads `HEAD` and the status of `path` (a file or folder; empty: the whole tree), which the next questions are likely about.
    /// False when they could not be read (`head` is then empty).
    bool refresh(std::string_view path = {});
    /// The commit the uncommitted changes sit on.
    [[nodiscard]] const std::string& head() const;
    /// The working tree's top directory.
    [[nodiscard]] const std::string& root() const { return root_; }
    /// Whether the text at `path` is not `HEAD`'s.
    [[nodiscard]] bool changed(std::string_view path) const;
    /// The immediate children of one directory as they are now, by name; a changed file's `oid` is its `idOf`, a folder's is empty or `HEAD`'s.
    [[nodiscard]] std::optional<std::vector<GitEntry>> children(const std::string& folder) const;
    /// The one child `path` names, as `children` of its directory would give it; nullopt when it is not there.
    [[nodiscard]] std::optional<GitEntry> entry(std::string_view path) const;
    /// What names the file's bytes as they are now: their content id, or, past `kMaxShownBytes`, `unread-<size>-<time>`. Empty when there is no file.
    [[nodiscard]] std::string idOf(std::string_view path) const;
    /// The size and presence of a file that `children` or `entry` gave, without its bytes.
    [[nodiscard]] FileStat stat(std::string_view path) const { return files_.stat(path); }
    /// The bytes on disk of a file that `children` or `entry` gave.
    [[nodiscard]] FileText text(std::string_view path) const;
    /// Questions put to git so far, for the session's counters.
    [[nodiscard]] std::size_t commands() const { return git_.commands().size() + statusReads_; }

    [[nodiscard]] History history(const std::string& to, const Scope& scope, std::size_t limit) const override;
    [[nodiscard]] std::optional<std::vector<PathChange>> changes(const std::string& parent, const std::string& revision) const override;
    [[nodiscard]] std::vector<FileText> read(const std::vector<FileRef>& refs) const override;
    [[nodiscard]] Listing list(const std::string& revision, const Scope& scope) const override;
    [[nodiscard]] std::optional<std::string> resolve(const std::string& name) const override;

private:
    struct State
    {
        std::string head;
        WorktreeChanges changed;                       ///< against `head`, of what was read
        std::set<std::string, std::less<>> read;       ///< the files and folders whose status is in `changed`; "" is the whole tree
        bool failed = false;                           ///< git could not answer: nothing here is to be believed
    };

    WorktreeTip(std::string root, GitSource git);
    /// With the status of `path` (empty: the whole tree) in it.
    [[nodiscard]] const State& state(std::string_view path = {}) const;
    /// The committed children of a directory of `HEAD`: they cannot change, so they are kept while `HEAD` stays.
    [[nodiscard]] const std::optional<std::vector<GitEntry>>& committed(const std::string& head, const std::string& folder) const;
    /// The children of `folder`, or only the one named `only`.
    [[nodiscard]] std::optional<std::vector<GitEntry>> merged(const std::string& folder, std::string_view only) const;
    /// The changes inside `scope`; a deletion and an addition of the same bytes are one rename.
    [[nodiscard]] std::vector<PathChange> changesIn(const Scope& scope) const;

    std::string root_;
    GitSource git_;
    FileSystemSource files_;
    mutable State state_;
    mutable std::map<std::string, std::optional<std::vector<GitEntry>>, std::less<>> committed_;   ///< by folder, of `committedAt_`
    mutable std::string committedAt_;
    mutable std::size_t statusReads_ = 0;
};

}  // namespace sub0canvas::app
