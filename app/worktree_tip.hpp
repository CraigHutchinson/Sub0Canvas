#pragma once
// A working tree as the tip of its repository's history (docs/GIT_SOURCE.md "The worktree view"): the commits of `HEAD`, and what is not committed as one
// more revision, `worktree` (kWorktreeRevision), whose parent is `HEAD`. What is here is what `git status` reports: tracked changes, and untracked files
// that are not ignored; an ignored file is not part of it. Texts are the bytes on disk.
#include "filesystem_source.hpp"
#include "git_source.hpp"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas::app {

/// What a working tree holds that `HEAD` does not: by path from its top directory, `added`, `modified` or `deleted` (a rename is a deletion and an
/// addition).
using WorktreeChanges = std::map<std::string, ChangeKind, std::less<>>;

/// The changes of the working tree whose top directory is `root`, asked of git in `repo` (a directory in it) and narrowed by `pathspec` (`pathspecArgs`).
[[nodiscard]] std::optional<WorktreeChanges> worktreeChanges(const std::string& repo, const std::string& root, const std::string& pathspec = {});

/// Call it from one thread at a time. It reads `HEAD` and the status once and keeps them until `refresh`.
class WorktreeTip final : public DocumentSource
{
public:
    /// nullopt: not a working tree (a bare repository), no commit yet, or the Git access asked for is not available.
    [[nodiscard]] static std::unique_ptr<WorktreeTip> open(const std::string& repo, GitAccess access = GitAccess::cli);

    /// The next question reads `HEAD` and the status again. False when they could not be read (`head` is then empty).
    bool refresh();
    /// The commit the uncommitted changes sit on.
    [[nodiscard]] const std::string& head() const;
    /// The working tree's top directory.
    [[nodiscard]] const std::string& root() const { return root_; }
    /// Whether the text at `path` is not `HEAD`'s.
    [[nodiscard]] bool changed(std::string_view path) const;
    /// The immediate children of one directory as they are now, by name; a file's `oid` is the content id of its bytes, a folder's is empty or `HEAD`'s.
    [[nodiscard]] std::optional<std::vector<GitEntry>> children(const std::string& folder) const;
    /// The bytes on disk of a file that is listed by `children`.
    [[nodiscard]] FileText text(std::string_view path) const;
    /// Git subprocesses so far, for the session's counters.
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
        WorktreeChanges changed;   ///< against `head`
    };

    WorktreeTip(std::string root, GitSource git);
    [[nodiscard]] const State& state() const;
    /// The changes inside `scope`; a deletion and an addition of the same bytes are one rename.
    [[nodiscard]] std::vector<PathChange> changesIn(const Scope& scope) const;

    std::string root_;
    GitSource git_;
    FileSystemSource files_;
    mutable std::optional<State> state_;
    mutable std::size_t statusReads_ = 0;
};

}  // namespace sub0canvas::app
