// The long-running reader (git_reader.hpp).
#include "git_reader.hpp"
#include "git_source.hpp"   // runGit

#include <sub0canvas/git_plumbing.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <utility>

namespace sub0canvas::app {

namespace {

/// What git sets to say which repository, index or object store a child works on.
constexpr const char* kRepositoryVariables[] = {"GIT_DIR",        "GIT_WORK_TREE",        "GIT_INDEX_FILE",
                                                "GIT_PREFIX",     "GIT_COMMON_DIR",       "GIT_OBJECT_DIRECTORY",
                                                "GIT_NAMESPACE",  "GIT_ALTERNATE_OBJECT_DIRECTORIES"};

/// Requests written before their answers are read. They must fit the pipe to git with room to spare, whatever the system: git stops reading when we stop
/// reading its answers, and a write that then waited for it would never return. A single longer request is read whole before git answers it.
constexpr std::size_t kRequestBytes = 2048;

constexpr std::chrono::milliseconds kExitWait{2000};

}  // namespace

sub0platform::ProcessSpec gitProcess(std::vector<std::string> arguments)
{
    sub0platform::ProcessSpec spec;
    spec.argv = std::move(arguments);
    // A bare repository is used only when named (`--git-dir`): one committed inside a repository would otherwise be found from its folder, and its config
    // run (`core.fsmonitor`, a filter). `runGit` names the ones that are not such content.
    spec.argv.insert(spec.argv.begin(), {"git", "-c", "safe.bareRepository=explicit"});
    spec.stderrTo = sub0platform::Inherit{};   // what git says of a failure is the user's to read
    // The repository asked for alone says which one: a git hook, or a tool run from one, exports GIT_DIR and friends, which would win over `-C` and send a
    // ref write into another repository. They are taken from the child alone: a native host may have its own Git subprocesses.
    spec.environment.unset.assign(std::begin(kRepositoryVariables), std::end(kRepositoryVariables));
    spec.environment.set = {{"GIT_NO_LAZY_FETCH", "1"}, {"GIT_TERMINAL_PROMPT", "0"}, {"GIT_OPTIONAL_LOCKS", "0"}};
    return spec;
}

/// What git has written, taken answer by answer: from a pipe still open, or all of it at once.
struct GitReader::Answers
{
    std::string held;                       ///< read from git and not yet taken
    std::size_t at = 0;                     ///< what of `held` is taken
    sub0platform::Pipe* pipe = nullptr;     ///< where more comes from, if anywhere

    /// Reads more into `held`; false when there is none to come.
    bool more()
    {
        if (!pipe) return false;
        held.erase(0, std::exchange(at, 0));
        std::array<char, 65536> buffer;   // not cleared: only what was read into it is taken
        const auto read = pipe->readSome(buffer.data(), buffer.size());
        if (!read || !*read || **read == 0) return false;
        held.append(buffer.data(), **read);
        return true;
    }

    std::optional<std::string> line()
    {
        for (;;) {
            if (const auto end = held.find('\n', at); end != std::string::npos) {
                std::string out = held.substr(at, end - at);
                at = end + 1;
                return out;
            }
            if (!more()) return std::nullopt;
        }
    }

    /// The next `count` bytes, added to `out`, or passed over when there is none.
    bool take(std::size_t count, std::string* out)
    {
        while (count > 0) {
            if (at == held.size() && !more()) return false;
            const std::size_t part = std::min(count, held.size() - at);
            if (out) out->append(held, at, part);
            at += part;
            count -= part;
        }
        return true;
    }

    /// The next answer, its object held only when it is no larger than `maxBytes`.
    std::optional<GitObject> next(std::size_t maxBytes)
    {
        const auto first = line();
        if (!first) return std::nullopt;
        const auto header = gitplumbing::parseCatFileHeader(*first);
        if (!header) return std::nullopt;
        GitObject object{.found = header->found, .type = std::string(header->type), .oid = std::string(header->oid), .size = header->size, .bytes = {}};
        if (header->follows) {
            const bool wanted = header->size <= maxBytes;
            if (wanted) object.bytes.reserve(header->size);
            std::string end;
            if (!take(header->size, wanted ? &object.bytes : nullptr) || !take(1, &end) || end != "\n") return std::nullopt;
        }
        return object;
    }
};

struct GitReader::Process
{
    sub0platform::Child child;
    sub0platform::PipeWriter ask;
    sub0platform::Pipe out;
    Answers answers;

    ~Process()
    {
        ask.close();           // ends git's input, and so git
        out = {};              // and one stopped writing an answer nobody will read is not waited for
        if (!child.wait(kExitWait)) {
            child.kill();
            static_cast<void>(child.wait());
        }
    }
};

GitReader::GitReader(std::string repo, GitReaderLife life) : repo_(std::move(repo)), life_(life) {}

GitReader::~GitReader() = default;

bool GitReader::start()
{
    // The repository's own directory, asked once: git is then run from elsewhere, so that on Windows the reader never keeps the working tree from being
    // renamed or removed.
    auto directory = runGit(repo_, {"rev-parse", "--absolute-git-dir"});
    if (!directory) return false;
    while (!directory->empty() && (directory->back() == '\n' || directory->back() == '\r')) directory->pop_back();
    auto spec = gitProcess({"--git-dir=" + *directory, "cat-file", "--batch"});
    std::error_code failed;
    spec.cwd = std::filesystem::temp_directory_path(failed);
    spec.stdinFrom = sub0platform::Piped{};
    spec.stdoutTo = sub0platform::Piped{};
    auto child = sub0platform::spawn(spec);
    if (!child) return false;
    process_ = std::make_unique<Process>();
    process_->child = std::move(*child);
    process_->ask = process_->child.takeStdin();
    process_->out = process_->child.takeStdout();
    process_->answers.pipe = &process_->out;
    started_ = used_ = std::chrono::steady_clock::now();
    if (!keeper_.joinable()) keeper_ = std::jthread([this](const std::stop_token& stop) { keep(stop); });
    wake_.notify_all();
    return true;
}

void GitReader::keep(const std::stop_token& stop)
{
    std::unique_lock lock(mutex_);
    while (!stop.stop_requested()) {
        if (!process_) {
            wake_.wait(lock, stop, [this] { return process_ != nullptr; });
            continue;
        }
        const auto until = std::min(used_ + life_.unused, started_ + life_.age);
        if (std::chrono::steady_clock::now() >= until) {
            process_.reset();
            asked_ = false;   // the next question is again perhaps the only one
            continue;
        }
        static_cast<void>(wake_.wait_until(lock, stop, until, [] { return false; }));
    }
}

bool GitReader::running()
{
    const std::scoped_lock lock(mutex_);
    return process_ != nullptr;
}

std::optional<std::vector<GitObject>> GitReader::exchange(const std::vector<std::string>& names, std::size_t maxBytes)
{
    std::vector<GitObject> out;
    out.reserve(names.size());
    std::string requests;
    while (out.size() < names.size()) {
        requests.clear();
        std::size_t sent = 0;
        for (std::size_t i = out.size(); i < names.size() && (sent == 0 || requests.size() + names[i].size() < kRequestBytes); ++i, ++sent)
            requests.append(names[i]).push_back('\n');
        if (!process_->ask.write(requests)) return std::nullopt;
        for (; sent > 0; --sent) {
            auto object = process_->answers.next(maxBytes);
            if (!object) return std::nullopt;
            out.push_back(std::move(*object));
        }
    }
    return out;
}

std::optional<std::vector<GitObject>> GitReader::ask(const std::vector<std::string>& names, std::size_t maxBytes)
{
    for (const auto& name : names)
        if (name.find_first_of(std::string_view("\r\n\0", 3)) != std::string::npos) return std::nullopt;
    const std::scoped_lock lock(mutex_);
    // The first question without a limit costs one process: a caller may ask nothing more. (With a limit, a large object must not be held to be passed over.)
    if (!std::exchange(asked_, true) && maxBytes == static_cast<std::size_t>(-1)) {
        std::string requests;
        for (const auto& name : names) requests.append(name).push_back('\n');
        auto raw = runGit(repo_, {"cat-file", "--batch"}, requests);
        if (!raw) return std::nullopt;
        Answers answers{.held = std::move(*raw)};
        std::vector<GitObject> out;
        out.reserve(names.size());
        while (out.size() < names.size()) {
            auto object = answers.next(maxBytes);
            if (!object) return std::nullopt;
            out.push_back(std::move(*object));
        }
        if (answers.at != answers.held.size()) return std::nullopt;   // more answers than names: none of them can be trusted to be in its place
        return out;
    }
    // A process that was already running may have been ended from outside: that one is replaced and asked again.
    for (bool fresh = !process_;; fresh = true) {
        if (!process_ && !start()) return std::nullopt;
        // A process left part way through an answer, by a failure or an exception, would answer the next question with the rest of this one.
        struct Drop
        {
            std::unique_ptr<Process>* process;
            ~Drop() { if (process) process->reset(); }
        } drop{&process_};
        if (auto out = exchange(names, maxBytes)) {
            drop.process = nullptr;
            used_ = std::chrono::steady_clock::now();
            return out;
        }
        if (fresh) return std::nullopt;
    }
}

}  // namespace sub0canvas::app
