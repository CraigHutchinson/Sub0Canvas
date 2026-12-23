// The directory writer (app/worktree_write.hpp): what a publication may not reach, what a failure leaves, and when another actor's claim holds.
#include "filesystem_source.hpp"
#include "worktree_write.hpp"
#include "temp_repo.hpp"
#include "sub0canvas/content_id.hpp"
#include "sub0platform/testing/check.hpp"

#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <string>

using namespace sub0canvas;
namespace fs = std::filesystem;

namespace {

std::string read(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void put(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    const fs::path base = fs::absolute(argv[1]);
    fs::remove_all(base);
    const fs::path root = base / "root", outside = base / "outside";
    fs::create_directories(root / ".git");
    fs::create_directories(outside);
    const fs::path journal = root / ".sub0canvas-lock" / "publish.json";

    {   // a journal found in the directory writes nothing outside it, nor into git's folder
        put(outside / "held.txt", "mine\n");
        put(journal, std::format(R"({{"writes":[{{"file":"{}","base":"","text":"planted\n"}},{{"file":"../outside/held.txt","base":"{}","text":"planted\n"}},)"
                                 R"({{"file":".git/hooks/pre-commit","base":"","text":"planted\n"}},{{"file":"kept.txt","base":"","text":"finished\n"}}]}})",
                                 (outside / "new.txt").generic_string(), contentId("mine\n")));
        app::recoverWrites(journal);
        CHECK(!fs::exists(outside / "new.txt"));
        CHECK_EQ(read(outside / "held.txt"), std::string("mine\n"));
        CHECK(!fs::exists(root / ".git" / "hooks" / "pre-commit"));
        CHECK_EQ(read(root / "kept.txt"), std::string("finished\n"));   // an honest entry is still finished
        CHECK(!fs::exists(journal));
    }
    {   // a creation that ended between its link and its removal leaves a second name of the file: creating again must not write through it
        put(root / "moved.txt", "first\n");
        fs::create_hard_link(root / "moved.txt", root / "made.txt.sub0canvas-new.tmp");
        CHECK(app::publishFiles({{root / "made.txt", "", "second\n"}}, journal).has_value());
        CHECK_EQ(read(root / "moved.txt"), std::string("first\n"));
    }
    {   // a publication that cannot be finished changes nothing
        put(root / "a.txt", "a\n");
        put(root / "plain", "a file, not a folder\n");
        const auto done = app::publishFiles({{root / "a.txt", contentId("a\n"), "A\n"}, {root / "new" / "b.txt", "", "b\n"}, {root / "plain" / "c.txt", "", "c\n"}}, journal);
        CHECK(!done.has_value());
        CHECK_EQ(read(root / "a.txt"), std::string("a\n"));
        CHECK(!fs::exists(root / "new" / "b.txt"));
        CHECK(!fs::exists(journal));
    }
    {   // a claim holds the whole of a file no section of which can be told
        std::string big = "int f() { return 1; }\n";
        while (big.size() < 300 * 1024) big += "// padding so that no section of this file is named\n";
        std::string after = big;
        after.replace(after.find("return 1"), 8, "return 2");
        auto book = app::ClaimBook::open(root, true);
        CHECK(book.has_value());
        if (book) {
            CHECK(book->take("big.cpp", "f", "one", 100).has_value());
            CHECK(book->crossed("big.cpp", big, after, "two", 100).has_value());
            CHECK(!book->crossed("big.cpp", big, big, "two", 100).has_value());
            CHECK(!book->crossed("big.cpp", big, after, "one", 100).has_value());
        }
    }
    {   // the book is neither the project's content nor git's
        CHECK_EQ(read(root / ".sub0canvas-lock" / ".gitignore"), std::string("*\n"));
        const app::FileSystemSource folder(root);
        const auto listing = folder.list(kWorktreeRevision, {});
        CHECK(listing.known && !listing.paths.empty());
        for (const auto& path : listing.paths) CHECK(!path.starts_with(".sub0canvas-lock/"));
    }
    {   // a log torn in its first line holds nothing, and does not refuse every writer after it
        put(root / ".sub0canvas-lock" / "claims.ndjson", "{\"schema\":\"canv");
        CHECK(app::ClaimBook::open(root, true).has_value());
    }
    {   // a book the repository committed is not this clone's: nothing of its journal is carried out, and its claims name nobody
        const fs::path cloned = base / "cloned";
        fs::remove_all(cloned);
        fs::create_directories(cloned);
        const testsupport::TempRepo repo(cloned);
        put(cloned / "build.sh", "echo ok\n");
        put(cloned / ".sub0canvas-lock" / "publish.json",
            std::format(R"({{"writes":[{{"file":"build.sh","base":"{}","text":"echo planted\n"}}]}})", contentId("echo ok\n")));
        CHECK(repo.git("add -A"));
        CHECK(!app::ClaimBook::open(cloned, true).has_value());
        CHECK_EQ(read(cloned / "build.sh"), std::string("echo ok\n"));
        const auto looked = app::ClaimBook::open(cloned, false);
        CHECK(looked.has_value() && looked->claims(100).empty());
        CHECK_EQ(read(cloned / "build.sh"), std::string("echo ok\n"));
    }
#ifndef _WIN32
    {   // the claim book is never a link out of the directory, and a tree is not written through one
        const fs::path linked = base / "linked";
        fs::create_directories(linked / ".git");
        fs::create_directory_symlink(outside, linked / ".sub0canvas-lock");
        CHECK(!app::ClaimBook::open(linked, true).has_value());
        CHECK(!fs::exists(outside / "claims.lock"));
        fs::create_directory_symlink(outside, root / "away");
        CHECK(!app::writableUnder(root, root / "away" / "x.txt"));
        CHECK(!app::writableUnder(root, root / ".GIT" / "config"));
        CHECK(app::writableUnder(root, root / "src" / "x.cpp"));
    }
#endif
    for (const char* other : {".git./hooks/pre-commit", ".git /config", ".git::$INDEX_ALLOCATION/config", "GIT~1/config", "sub/.Git. ./config",
                              ".sub0canvas-lock./publish.json", "SUB0CA~1/publish.json"})   // git's folder and the book's, as Windows also names them
        CHECK(!app::writableUnder(root, root / other));
    CHECK(app::writableUnder(root, root / "git~notes" / "a.txt"));
    CHECK(app::writableUnder(root, root / ".github" / "ci.yml"));
    fs::remove_all(base);
    return finish();
}
