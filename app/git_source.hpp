#pragma once
// The git DocumentSource (docs/BACKBONE.md section 5, amendments A20 and A21): runs git and hands its output to the library's pure parsers
// (sub0canvas/git_plumbing.hpp). It is the process runner the library may not be.
//
// How it keeps to A21: history is `git log --first-parent -- <scope>`, which uses the commit-graph and its changed-path Bloom filters when the repository has
// them (it never walks a revision that did not change the scope); objects, folders and revision names are read through one
// `git cat-file --batch` kept running (git_reader.hpp); a scope's files come from `ls-tree` of the scope only, never the whole tree. Nothing is fetched: GIT_NO_LAZY_FETCH and GIT_TERMINAL_PROMPT keep a partial clone's missing objects missing, which the source reports as unknown (A20).
#include <sub0canvas/git_plumbing.hpp>
#include <sub0canvas/source.hpp>

#include <cstddef>
#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sub0canvas::app {


enum class GitAccess { cli, libgit2 };

struct GitEntry {
    std::string name, oid;
    bool folder = false;
};

/// A file read no further than a limit: over it, `file` is unknown and `size` says how large it is; otherwise `size` is the text's.
struct BoundedText {
    FileText file;
    std::size_t size = 0;
    std::string oid;   ///< the blob's id; empty when there is no blob to name
};

class GitReader;
struct GitObject;

/// Not thread-safe: its const questions record commands and cache answers, so call one instance from one thread at a time. Threads that must ask at the same
/// time each open their own.
class GitSource final : public DocumentSource
{
public:
    /// A local repository (a working tree or a bare one). Git child processes are configured to avoid lazy fetches and prompts.
    explicit GitSource(std::string repo, GitAccess access = GitAccess::cli);

    /// The immediate children of one directory at a resolved commit, or nullopt if unavailable.
    [[nodiscard]] std::optional<std::vector<GitEntry>> children(const std::string& revision, const std::string& folder) const;
    /// Read an immutable blob ID from an advertised tree entry.
    [[nodiscard]] FileText blob(const std::string& oid) const;
    /// `blob`, and one file of `read`, without ever holding a file over `maxBytes`.
    [[nodiscard]] BoundedText blobWithin(const std::string& oid, std::size_t maxBytes) const;
    [[nodiscard]] BoundedText fileWithin(const FileRef& ref, std::size_t maxBytes) const;
    /// True when the optional in-process reader is open for this repository.
    [[nodiscard]] bool hasNativeAccess() const { return static_cast<bool>(native_); }

    [[nodiscard]] History history(const std::string& to, const Scope& scope, std::size_t limit) const override;
    [[nodiscard]] std::optional<std::vector<PathChange>> changes(const std::string& parent, const std::string& revision) const override;
    [[nodiscard]] std::vector<FileText> read(const std::vector<FileRef>& refs) const override;
    [[nodiscard]] Listing list(const std::string& revision, const Scope& scope) const override;
    [[nodiscard]] std::optional<std::string> resolve(const std::string& name) const override;

    /// The subject line of a commit, for display (not part of the source seam: identity never depends on it).
    [[nodiscard]] std::optional<std::string> subject(const std::string& revision) const;

    /// How many times git has been asked, through a command or the reader.
    [[nodiscard]] std::size_t asked() const { return asked_; }
    /// Records what is asked from here on, for tracing and for tests. Off by default: a source that lives with a server would keep the list for as long.
    void keepCommands() { keeping_ = true; }
    /// What was asked since `keepCommands`: a command's arguments after `-C <repo>`, joined by spaces, and of the reader `cat-file --batch` (texts),
    /// `reader folder <revision>:<folder>` or `reader commit <name>`.
    [[nodiscard]] const std::vector<std::string>& commands() const { return commands_; }

private:
    /// Runs `git -C repo --literal-pathspecs <args>` with `input` on its standard input; the output, or nullopt when git exited non-zero.
    [[nodiscard]] std::optional<std::string> run(std::vector<std::string> args, std::string_view input = {}) const;
    /// One question to the reader, recorded as `traced`.
    [[nodiscard]] std::optional<std::vector<GitObject>> ask(std::string traced, const std::vector<std::string>& names,
                                                           std::size_t maxBytes = static_cast<std::size_t>(-1)) const;
    void record(std::string asked) const;
    [[nodiscard]] bool shallow() const;
    /// True when the revision's tree is readable and holds no document at the path.
    [[nodiscard]] bool lacks(const FileRef& ref) const;

    struct NativeGit;
    std::string repo_;
    std::shared_ptr<NativeGit> native_;
    std::shared_ptr<GitReader> reader_;   ///< shared by copies, which it answers one at a time
    mutable std::vector<std::string> commands_;
    mutable std::size_t asked_ = 0;
    bool keeping_ = false;
    mutable std::optional<bool> shallow_;
    mutable std::set<std::string, std::less<>> verifiedCommits_;
    mutable std::set<std::string> boundary_;   ///< the commits a shallow clone cut off (its `shallow` file)
};

/// Whether git can be given `value` as a revision: not empty, not read as an option, and one line (`cat-file`'s requests are lines).
[[nodiscard]] bool revisionName(const std::string& value);

/// Environment variables set for the git child alone, name and value.
using GitEnvironment = std::vector<std::pair<std::string, std::string>>;

/// The one git runner: `git -C repo <args>` with `input` on its standard input and `environment` set for the child; the output, or nullopt when git could not
/// run or exited non-zero. No shell reads the arguments. The child works on `repo` whatever repository variables this process carries.
[[nodiscard]] std::optional<std::string> runGit(const std::string& repo, const std::vector<std::string>& args, std::string_view input = {},
                                                const GitEnvironment& environment = {});

inline constexpr std::size_t kAnySize = static_cast<std::size_t>(-1);

/// The objects `names` (ids or `revision:path`, one answer each, in order) through `git cat-file --batch`, or why they could not be asked. A file is present;
/// what is not a file is missing; what this clone does not hold is unknown, and so is a file over `maxBytes`, which is never read.
[[nodiscard]] std::expected<std::vector<FileText>, std::string> catFileBatch(const std::string& repo, const std::vector<std::string>& names,
                                                                             std::size_t maxBytes = kAnySize);

/// The pathspec arguments of a scope: `--`, then each entry; none for the whole tree.
[[nodiscard]] std::vector<std::string> pathspecArgs(const Scope& scope);

}  // namespace sub0canvas::app
