#include "filesystem_source.hpp"
#include "sub0platform/testing/check.hpp"

#include <filesystem>
#include <fstream>

using namespace sub0canvas;
namespace fs = std::filesystem;

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    const fs::path root(argv[1]);
    fs::create_directories(root / "src");
    std::ofstream(root / "z.txt", std::ios::binary) << "last\n";
    std::ofstream(root / "src" / "b.cpp", std::ios::binary) << "b\r\n";
    std::ofstream(root / "src" / "a.cpp", std::ios::binary) << "a\n";

    fs::create_directories(root / "src" / ".git" / "objects");   // a nested repository's store is never listed
    std::ofstream(root / "src" / ".git" / "objects" / "ab", std::ios::binary) << "blob";
    const app::FileSystemSource source(root);
    const auto listing = source.list("worktree", {});
    CHECK(listing.known && listing.paths == (std::vector<std::string>{"src/a.cpp", "src/b.cpp", "z.txt"}));
    const auto scoped = source.list("worktree", {"src/", "src/a.cpp", "missing"});
    CHECK(scoped.known && scoped.paths == (std::vector<std::string>{"src/a.cpp", "src/b.cpp"}));
    CHECK(source.list("worktree", {"gone"}).known);
    CHECK(!source.list("worktree", {".."}).known);
    CHECK(!source.list("HEAD", {}).known);
    CHECK(source.resolve("worktree") == "worktree" && !source.resolve("HEAD"));

    const auto read = source.read({{"worktree", "src/b.cpp"}, {"worktree", "missing"}, {"worktree", "src"},
                                   {"worktree", "../outside"}, {"HEAD", "src/a.cpp"}});
    CHECK_EQ(read.size(), std::size_t{5});
    if (read.size() == 5) {
        CHECK(read[0].presence == Presence::present && read[0].text == "b\r\n");
        CHECK(read[1].presence == Presence::absent && read[2].presence == Presence::absent);
        CHECK(read[3].presence == Presence::unknown && read[4].presence == Presence::unknown);
    }
    const auto history = source.history("worktree", {"src/a.cpp"}, 1);
    CHECK(history.commits.size() == 1 && !history.cut);
    if (!history.commits.empty()) {
        const auto& commit = history.commits.front();
        CHECK(commit.info.id == "worktree" && commit.changes.size() == 1);
        if (!commit.changes.empty())
            CHECK(commit.changes.front().kind == ChangeKind::added && commit.changes.front().path == "src/a.cpp");
    }
    CHECK(!source.changes("", "worktree"));
    const app::FileSystemSource unavailable(root / "does not exist");
    CHECK(!unavailable.resolve("worktree") && !unavailable.list("worktree", {}).known);
    return finish();
}
