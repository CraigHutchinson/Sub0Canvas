#pragma once
// A review document's log as Sub0Canvas keeps it in a clone (docs/AGENT_REVIEW.md sections 4 and 5): two `fabric-ref-1` stores (a shared one and a private,
// never-pushed one), read as one consistent cut (Sub0Fabric contract C3), the clone's id, and the one lock per document and writer that covers both (W1, W2).
#include "git_ref_log.hpp"

#include <sub0canvas/body_store.hpp>

#include "sub0canvas/store.hpp"

#include <sub0platform/file.hpp>

#include <chrono>
#include <expected>
#include <functional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas::app {

/// The git common directory of `repo` (shared by its linked worktrees).
[[nodiscard]] std::expected<std::string, std::string> gitCommonDir(const std::string& repo);

/// The texts of a repository as git blobs: a body's id is the blob's (`contentId`, so the repository uses SHA-1). A blob is kept by git's collector once a
/// log batch refers to it.
class GitBodyStore final : public BodyStore
{
public:
    explicit GitBodyStore(std::string repo) : repo_(std::move(repo)) {}
    [[nodiscard]] std::expected<std::string, std::string> put(std::string_view body) override;
    [[nodiscard]] std::optional<std::string> get(std::string_view id) const override;

private:
    std::string repo_;
};

class GitRefDocument
{
public:
    /// The document `name` of the repository at `repo`; empty: `document` in the committed `.sub0canvas/config.json`, else `main`.
    [[nodiscard]] static std::expected<GitRefDocument, std::string> open(const std::string& repo, std::string name = {});

    [[nodiscard]] const std::string& name() const { return name_; }
    [[nodiscard]] const GitRefLog& shared() const { return shared_; }
    [[nodiscard]] const GitRefLog& local() const { return local_; }
    /// Where the texts that `canvas.edit` events name are kept.
    [[nodiscard]] BodyStore& bodies() { return bodies_; }

    /// The writer `actor` of this clone: `{cloneId, actor}`. The id is made once and kept in the clone's configuration (`sub0canvas.cloneId`); with
    /// `create` false (a read) nothing is written, and a clone that has no id yet answers with an empty namespace.
    [[nodiscard]] std::expected<WriterId, std::string> writer(const std::string& actor, bool create = true);

    /// The one lock of this clone for writing the files of a working tree, whoever writes and into whichever log. Take it before `lock`.
    [[nodiscard]] std::expected<sub0platform::FileLock, std::string> lockWorktree(std::chrono::milliseconds wait = std::chrono::seconds{10}) const;
    /// The one lock for `actor` on this document, held across both stores for a read, a stamp and an append. Waits up to `wait` for another holder; the error
    /// names the lock file. The operating system releases it if the process dies.
    [[nodiscard]] std::expected<sub0platform::FileLock, std::string> lock(const std::string& actor,
                                                                          std::chrono::milliseconds wait = std::chrono::seconds{10}) const;

    /// Both stores' events, from one consistent cut: the tips of both are read, read again, and used only when the two readings agree. `betweenReadings` is a
    /// seam for the test that moves a ref in between.
    [[nodiscard]] std::expected<std::vector<Event>, std::string> replay(const std::function<void()>& betweenReadings = {});

    /// The events that arrived since the last `replay` or `refresh`, this process's own appends included, merged. Call `replay` first.
    [[nodiscard]] std::expected<std::vector<Event>, std::string> refresh();

    /// Appends a command's events, at most one commit a store. `sub.*` events (a reader's own state) and `canvas.*` events (source text) always go to the private store, as does everything when
    /// `keepLocal`, and anything about an item the private store holds (so a reply to a private comment is not published). A `command.*` receipt goes
    /// with the events it records, and to the private store when any of them does or there are none. A `canvas.edit` keeps the
    /// texts it names (`bodies()`) with it; one whose text is not held is refused. Call it holding the lock, after `replay`.
    /// The answer says whether something was kept back that `keepLocal` did not ask for: an event about an item the private store holds, which the caller
    /// should be told, or it reads as published.
    [[nodiscard]] std::expected<bool, std::string> append(const WriterId& writer, const std::vector<Event>& batch, bool keepLocal);
    /// For a caller whose store already holds what it appended: `refresh` then does not read those commits back. Call it after a successful `append`.
    void holdAppended();
    /// The repository's git common directory, as found when the document was opened.
    [[nodiscard]] const std::string& commonDir() const { return commonDir_; }

private:
    GitRefDocument(std::string repo, std::string commonDir, std::string name, GitRefLog shared, GitRefLog local)
        : repo_(std::move(repo)), commonDir_(std::move(commonDir)), name_(std::move(name)), shared_(std::move(shared)), local_(std::move(local)), bodies_(repo_)
    {
    }

    std::string repo_, commonDir_, name_;
    GitRefLog shared_, local_;
    GitBodyStore bodies_;
    RefTips sharedRead_, localRead_;   ///< the tips of the last cut
    std::set<std::string, std::less<>> privateSubjects_;
};

}  // namespace sub0canvas::app
