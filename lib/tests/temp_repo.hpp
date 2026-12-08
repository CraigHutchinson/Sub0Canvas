#pragma once
// A throwaway git repository for the tests that write refs. It asserts that the repository git resolves is inside its own temporary directory BEFORE anything
// is written: that directory may sit inside this checkout, where a failed `git init` would otherwise send the writes to the real repository.
#include "git_source.hpp"

#include <cstdlib>
#include <filesystem>
#include <print>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace testsupport {

inline void removeTree(const std::filesystem::path& root)
{
    std::error_code ec;
    if (!std::filesystem::exists(root, ec)) return;
    for (auto it = std::filesystem::recursive_directory_iterator(root, ec); !ec && it != std::filesystem::recursive_directory_iterator{}; it.increment(ec))
        std::filesystem::permissions(it->path(), std::filesystem::perms::owner_write, std::filesystem::perm_options::add, ec);   // git's objects are read-only
    std::filesystem::remove_all(root, ec);
}

/// A test's command as arguments: words apart at spaces, one in double quotes kept whole.
inline std::vector<std::string> words(const std::string& command)
{
    std::vector<std::string> out;
    std::string word;
    bool quoted = false, any = false;
    for (const char c : command) {
        if (c == '"') { quoted = !quoted; any = true; }
        else if (c == ' ' && !quoted) {
            if (any) out.push_back(std::exchange(word, {}));
            any = false;
        } else { word += c; any = true; }
    }
    if (any) out.push_back(std::move(word));
    return out;
}

class TempRepo
{
public:
    /// A new repository at `path` (removed first); `bare` for one to push to.
    explicit TempRepo(const std::filesystem::path& path, bool bare = false) : path_(std::filesystem::absolute(path))
    {
        removeTree(path_);
        std::filesystem::create_directories(path_);
        if (!git(bare ? "init --quiet --bare" : "init --quiet")) stop("git init failed");
        const auto dir = sub0canvas::app::runGit(this->path(), {"rev-parse", "--absolute-git-dir"});
        if (!dir) stop("no git directory");
        std::string found = *dir;
        while (!found.empty() && (found.back() == '\n' || found.back() == '\r')) found.pop_back();
        std::error_code ec;
        const auto relative = std::filesystem::relative(found, path_, ec);
        if (ec || relative.empty() || relative.string().starts_with("..")) stop("the git directory is outside the temporary directory: " + found);
    }

    [[nodiscard]] std::string path() const { return path_.string(); }
    [[nodiscard]] bool git(const std::string& args) const { return sub0canvas::app::runGit(path_.string(), words(args)).has_value(); }
    [[nodiscard]] std::string out(const std::string& args) const
    {
        std::string text = sub0canvas::app::runGit(path_.string(), words(args)).value_or("");
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
        return text;
    }

private:
    [[noreturn]] static void stop(const std::string& why)
    {
        std::println(stderr, "temp repository: {}", why);
        std::exit(2);
    }
    std::filesystem::path path_;
};

}  // namespace testsupport
