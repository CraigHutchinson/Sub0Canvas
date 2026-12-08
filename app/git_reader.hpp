#pragma once
// `git cat-file --batch` left running for one repository, so that an object costs a round trip on two pipes rather than a process
// (docs/GIT_SOURCE.md). Also how git's child processes are set up, for this and for `runGit`.
#include <sub0platform/process.hpp>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace sub0canvas::app {

/// `git <arguments>` as the app starts it: without the variables that would name another repository than the one asked, never fetching or prompting, and
/// with its standard error left to this process.
[[nodiscard]] sub0platform::ProcessSpec gitProcess(std::vector<std::string> arguments);

/// One answer of the reader.
struct GitObject
{
    bool found = false;      ///< false: no object of that name is here (or more than one)
    std::string type;        ///< "blob", "tree", "commit" (a submodule's too, which this clone does not hold) or "tag"
    std::string oid;
    std::size_t size = 0;
    std::string bytes;       ///< the object; empty when `size` is over the limit asked, or for a submodule
};

/// How long a process is kept: ended after `unused` without a question, and `age` after it started however busy. A running `cat-file` keeps the packs it has
/// read open (on Windows git then cannot remove them) and does not see a repository replaced, or a `git replace`, so it is not kept for long.
struct GitReaderLife
{
    std::chrono::milliseconds unused{2000};
    std::chrono::milliseconds age{10000};
};

/// The first question is answered by a `cat-file` of its own, so that a caller who asks only once pays for one process; the second starts one that stays
/// (`GitReaderLife`), and a thread ends it when its time is up. Safe to call from several threads: one question is answered at a time.
class GitReader
{
public:
    explicit GitReader(std::string repo, GitReaderLife life = {});
    GitReader(const GitReader&) = delete;
    GitReader& operator=(const GitReader&) = delete;
    ~GitReader();

    /// The objects `names` (ids, or anything git reads as one: `revision:path`, `name^{commit}`), one answer each, in order. An object over `maxBytes` is
    /// passed over, never held. nullopt when a name holds a line break or a NUL, or git cannot be run or does not answer as it should; the process is then
    /// ended, and the next call starts another.
    [[nodiscard]] std::optional<std::vector<GitObject>> ask(const std::vector<std::string>& names, std::size_t maxBytes = static_cast<std::size_t>(-1));

    /// Whether a process is being kept now.
    [[nodiscard]] bool running();

private:
    struct Answers;
    struct Process;
    [[nodiscard]] bool start();
    void keep(const std::stop_token& stop);
    [[nodiscard]] std::optional<std::vector<GitObject>> exchange(const std::vector<std::string>& names, std::size_t maxBytes);

    std::mutex mutex_;
    std::string repo_;
    std::unique_ptr<Process> process_;
    bool asked_ = false;
    GitReaderLife life_;
    std::chrono::steady_clock::time_point started_, used_;
    std::condition_variable_any wake_;
    std::jthread keeper_;   ///< ends the process when its time is up; last, so that it is joined before what it uses is destroyed
};

}  // namespace sub0canvas::app
