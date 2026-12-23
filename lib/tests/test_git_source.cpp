#include "temp_repo.hpp"
#include "browse_session.hpp"
#include "git_reader.hpp"
#include "git_source.hpp"
#include "filesystem_source.hpp"
#include "sub0canvas/content_id.hpp"
#include "sub0canvas/memory_source.hpp"
#include "sub0canvas/outline.hpp"
#include "sub0canvas/resolver.hpp"
#include "sub0platform/testing/check.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

using namespace sub0canvas;
namespace fs = std::filesystem;

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    const fs::path repo = argv[1];
    ::removeTree(repo);
    CHECK(!fs::exists(repo));
    fs::create_directories(repo);
    const auto git = [&](const std::vector<std::string>& args) { return app::runGit(repo.string(), args).has_value(); };
    const auto write = [&](int value) {
        for (const auto* path : {"a.cpp", "b.cpp"}) {
            std::ofstream file(repo / path, std::ios::binary | std::ios::trunc);
            file << "int f() { return " << value << "; }\n";
        }
    };
    CHECK(git({"init", "--quiet"}));
    write(1);
    fs::create_directories(repo / "assets");
    const std::string foldText = "int first;\nint f() {\n    int x = 1;\n    x++;\n    return x;\n}\n";
    std::ofstream(repo / "assets" / "fold.cpp", std::ios::binary) << foldText;
    std::ofstream(repo / "assets" / "deps.cmake", std::ios::binary)
        << "CPMAddPackage(\n  NAME Fixture\n  GIT_TAG v1\n  DOWNLOAD_ONLY YES\n)\n"
           "function(configure)\nendfunction()\n"
           "CPMAddPackage(\n  NAME Fixture\n  GIT_TAG v2\n)\n";
    const std::string raw{"a\0b\r\n", 5};
    {
        std::ofstream blob(repo / "assets" / "raw.bin", std::ios::binary);
        blob.write(raw.data(), static_cast<std::streamsize>(raw.size()));
    }
    {
        std::ofstream oversized(repo / "assets" / "large.txt", std::ios::binary);
        oversized << std::string(256 * 1024 + 1, 'x');
    }
    fs::create_directories(repo / "wide");
    for (int i = 100; i <= 228; ++i) {
        std::ofstream entry(repo / "wide" / std::to_string(i));
    }
    for (const auto* name : {"z", "z.c"}) {
        fs::create_directories(repo / "wide" / name);
        std::ofstream(repo / "wide" / name / "child.txt") << "inside\n";
    }
    CHECK(git({"add", "a.cpp", "b.cpp", "assets", "wide"}));
    CHECK(git({"-c", "user.name=Test", "-c", "user.email=test@example.test", "commit", "--quiet", "-m", "first"}));
    app::GitSource source(repo.string());
    const auto first = source.resolve("HEAD");
    CHECK(first.has_value());
    CHECK(!source.resolve("later"));
    if (!first) return finish();
    const auto texts = source.read({{*first, "assets/raw.bin"}, {*first, "assets"}, {std::string(40, '0'), "a.cpp"}, {*first, "assets/raw.bin"}});
    CHECK(texts.size() == 4);
    if (texts.size() == 4) {
        CHECK(texts[0].presence == Presence::present && texts[0].text == raw);
        CHECK(texts[1].presence == Presence::absent);
        CHECK(texts[2].presence == Presence::unknown);
        CHECK(texts[3].presence == Presence::present && texts[3].text == raw);
    }
    // A path the revision lacks is a known fact, also below a file or a folder that is not there.
    for (const auto& text : source.read({{*first, "nope.cpp"}, {*first, "assets/nope.cpp"}, {*first, "a.cpp/below"}, {*first, "nowhere/at/all"}}))
        CHECK(text.presence == Presence::absent);
    const MemorySource::Files foldTexts{{"assets/fold.cpp", foldText}};
    const MemorySource memory(foldTexts, *first);
    const app::FileSystemSource worktree(repo);
    const auto checkFold = [&](const DocumentSource& gitSource) {
        for (const auto level : {FoldLevel::line, FoldLevel::names, FoldLevel::signatures, FoldLevel::declarations, FoldLevel::full}) {
            const FoldSpec spec{level, {}};
            const std::vector<FileRef> pinnedRefs{{*first, "assets/fold.cpp"}};
            const auto expected = renderFoldView(foldView(memory, pinnedRefs, spec).front().view);
            const auto gitView = foldView(gitSource, pinnedRefs, spec);
            CHECK(gitView.front().presence == Presence::present);
            CHECK_EQ(renderFoldView(gitView.front().view), expected);
            const auto actual = foldView(worktree, {{kWorktreeRevision, "assets/fold.cpp"}}, spec);
            CHECK(actual.front().presence == Presence::present);
            CHECK_EQ(renderFoldView(actual.front().view), expected);
        }
    };
    checkFold(source);
    RevisionIndex index(source);
    const Scope scope{"a.cpp", "b.cpp"};
    HistoryDocument pinned(index, source, scope, "HEAD");
    CHECK(pinned.revision() == *first);
    CHECK(pinned.text("a.cpp").text && pinned.text("a.cpp").text->contains("return 1"));
    auto browse = io::BrowseSession::open(repo.string(), "HEAD");
    CHECK(browse.has_value() && browse->revision() == *first);
    CHECK(io::BrowseSession::open(repo.string(), "missing-ref").error_or(io::BrowseError::invalidPath)
          == io::BrowseError::openUnavailable);
    write(2);
    CHECK(git({"add", "a.cpp", "b.cpp"}));
    CHECK(git({"-c", "user.name=Test", "-c", "user.email=test@example.test", "commit", "--quiet", "-m", "second"}));
    CHECK(git({"branch", "later"}));
    const auto second = source.resolve("HEAD");
    CHECK(second.has_value() && second != first);
    if (!second) return finish();
    CHECK(source.resolve("later") == second);
    const auto checkBrowse = [&](io::BrowseSession& session) {
        CHECK(session.revision() == *first);
        const auto uncached = session.file("a.cpp");
        CHECK(uncached && uncached->status == io::BrowseFileStatus::text && uncached->text.contains("return 1"));
        const auto root = session.tree("");
        CHECK(root && root->entries.size() == 4 && !root->next);
        const auto cached = session.file("a.cpp");
        CHECK(cached && cached->blocks.size() == 1 && cached->blocks.front().first == 1 && cached->blocks.front().last == 1);
        CHECK(uncached && cached && !uncached->blocks.empty() && !cached->blocks.empty()
              && uncached->blocks.front().id == cached->blocks.front().id);
        const auto cold = session.stats();
        const auto page = session.tree("wide");
        CHECK_EQ(session.stats().entriesListed - cold.entriesListed, std::size_t{131});
        CHECK(page && page->entries.size() == 128 && page->entries.front().name == "100" && page->next == 128);
        if (page && page->next) {
            const auto tail = session.tree("wide", *page->next);
            CHECK(tail && tail->entries.size() == 3 && tail->entries.front().name == "228" && !tail->next);
        }
        const auto before = session.stats();
        const auto ordered = session.tree("wide", 0, io::BrowseOrder::foldersFirst);
        CHECK(ordered && ordered->entries.size() == 128 && ordered->next == 128);
        if (ordered && ordered->entries.size() == 128) {
            CHECK(ordered->entries[0].folder && ordered->entries[0].name == "z");
            CHECK(ordered->entries[1].folder && ordered->entries[1].name == "z.c");
            CHECK(!ordered->entries[2].folder && ordered->entries[2].name == "100");
        }
        const auto tail = session.tree("wide", 128, io::BrowseOrder::foldersFirst);
        CHECK(tail && tail->entries.size() == 3 && tail->entries.front().name == "226" && tail->entries.back().name == "228" && !tail->next);
        CHECK_EQ(session.stats().entriesListed, before.entriesListed);
        CHECK_EQ(session.stats().gitCommands, before.gitCommands);
        CHECK(session.file("wide/228").value_or(io::BrowseFile{}).status == io::BrowseFileStatus::text);
        CHECK_EQ(session.stats().oidReads, before.oidReads + 1);
        CHECK(session.tree("wide", 132).error_or(io::BrowseError::invalidPath) == io::BrowseError::cursorPastFolder);
        CHECK(session.tree("missing").error_or(io::BrowseError::invalidPath) == io::BrowseError::folderUnavailable);
        CHECK(session.tree("../wide").error_or(io::BrowseError::folderUnavailable) == io::BrowseError::invalidPath);
        CHECK(session.file("").error_or(io::BrowseError::openUnavailable) == io::BrowseError::invalidPath);
        const auto cmake = session.file("assets/deps.cmake");
        CHECK(cmake && cmake->status == io::BrowseFileStatus::text && cmake->blocks.size() == 3);
        if (cmake && cmake->blocks.size() == 3) {
            const auto& command = cmake->blocks[0];
            CHECK(command.name == "CPMAddPackage(Fixture)" && command.first == 1 && command.last == 5 && !command.id.empty());
            CHECK(cmake->blocks[1].name == "configure" && !cmake->blocks[1].id.empty());
            CHECK(command.id != cmake->blocks[1].id);
            CHECK(cmake->blocks[2].name == command.name && !cmake->blocks[2].id.empty() && cmake->blocks[2].id != command.id);
            const auto repeat = session.file("assets/deps.cmake");
            CHECK(repeat && repeat->blocks.size() == 3 && repeat->blocks[0].id == command.id);
        }
        const auto binary = session.file("assets/raw.bin");
        CHECK(binary && binary->status == io::BrowseFileStatus::binary && binary->bytes == raw.size() && binary->text.empty());
        const auto large = session.file("assets/large.txt");
        CHECK(large && large->status == io::BrowseFileStatus::oversized && large->bytes == 256 * 1024 + 1 && large->text.empty());
        const auto missing = session.file("missing");
        CHECK(missing && missing->status == io::BrowseFileStatus::unavailable);
        const auto stats = session.stats();
        CHECK(stats.pathReads >= 1 && stats.oidReads >= 1);
    };
    if (browse) checkBrowse(*browse);
#ifdef SUB0CANVAS_HAS_LIBGIT2
    app::GitSource direct(repo.string(), app::GitAccess::libgit2);
    CHECK(direct.hasNativeAccess());
    CHECK(direct.resolve("HEAD") == second && direct.resolve(*first) == first);
    const auto directReads = direct.read({{*first, "assets/raw.bin"}, {*first, "assets"}, {std::string(40, '0'), "a.cpp"}, {*second, "a.cpp"}});
    CHECK(directReads.size() == 4);
    if (directReads.size() == 4) {
        CHECK(directReads[0].presence == Presence::present && directReads[0].text == raw);
        CHECK(directReads[1].presence == Presence::absent);
        CHECK(directReads[2].presence == Presence::unknown);
        CHECK(directReads[3].presence == Presence::present && directReads[3].text.contains("return 2"));
    }
    for (const auto& text : direct.read({{*first, "nope.cpp"}, {*first, "assets/nope.cpp"}, {*first, "a.cpp/below"}, {*first, "nowhere/at/all"}}))
        CHECK(text.presence == Presence::absent);
    checkFold(direct);
    CHECK(direct.asked() == 0);
    auto nativeBrowse = io::BrowseSession::open(repo.string(), *first, app::GitAccess::libgit2);
    CHECK(nativeBrowse.has_value());
    if (nativeBrowse) {
        checkBrowse(*nativeBrowse);
        CHECK(nativeBrowse->stats().gitCommands == 0);
    }
#else
    CHECK(io::BrowseSession::open(repo.string(), *first, app::GitAccess::libgit2).error_or(io::BrowseError::invalidPath)
          == io::BrowseError::openUnavailable);
#endif
    CHECK(pinned.text("b.cpp").text && pinned.text("b.cpp").text->contains("return 1"));
    HistoryDocument tip(index, source, scope, "HEAD");
    CHECK(tip.text("b.cpp").text && tip.text("b.cpp").text->contains("return 2"));
    // An object this clone does not hold is unknown, not absent.
    const auto held = app::runGit(repo.string(), {"rev-parse", *first + ":assets/fold.cpp"});
    CHECK(held && held->size() >= 40);
    if (held && held->size() >= 40) {
        const auto object = repo / ".git" / "objects" / held->substr(0, 2) / held->substr(2, 38);
        fs::permissions(object, fs::perms::owner_write, fs::perm_options::add);
        CHECK(fs::remove(object));
        const auto gone = source.read({{*first, "assets/fold.cpp"}});
        CHECK(gone.size() == 1 && gone.front().presence == Presence::unknown);
    }
    // R-BLK-12: a session follows the identity policy of the revision it shows, and of a working tree the file there.
    fs::create_directories(repo / ".sub0canvas");
    const auto policy = [&](std::string_view identity) {
        std::ofstream(repo / ".sub0canvas" / "config.json", std::ios::binary | std::ios::trunc) << "{\"identity\": " << identity << "}\n";
    };
    policy(R"({"cpp": ["class"]})");
    CHECK(git({"add", ".sub0canvas/config.json"}));
    CHECK(git({"-c", "user.name=Test", "-c", "user.email=test@example.test", "commit", "--quiet", "-m", "policy"}));
    const auto blocksOf = [](io::BrowseSession& session) {
        const auto file = session.file("a.cpp");
        return file ? file->blocks.size() : std::size_t{99};
    };
    auto narrowed = io::BrowseSession::open(repo.string(), "HEAD");
    auto working = io::BrowseSession::open(repo.string(), kWorktreeRevision);
    CHECK(narrowed && working);
    if (narrowed && working) {
        CHECK_EQ(blocksOf(*narrowed), std::size_t{0});
        CHECK_EQ(blocksOf(*working), std::size_t{0});
        policy(R"({"cpp": ["function"]})");
        CHECK(working->refresh());
        CHECK_EQ(blocksOf(*working), std::size_t{1});
    }
    // A replay follows the policy each commit wrote, though no commit of the scope changed with it, and holds what the policy dropped.
    RevisionIndex::Options following;
    following.policyPath = ".sub0canvas/config.json";
    following.readPolicy = [](std::string_view text) -> std::optional<IdentityPolicy> {
        IdentityPolicy read;
        read.kinds["cpp"] = {text.contains("\"class\"") ? "class" : "function"};
        return read;
    };
    RevisionIndex replay(source, following);
    const auto before = replay.at({"a.cpp"}, *second);
    const auto after = replay.at({"a.cpp"}, "HEAD");
    CHECK(before.has_value() && after.has_value());
    if (before && after) {
        const auto blocks = (*before)->index.blocks("a.cpp");
        CHECK_EQ(blocks.size(), std::size_t{1});
        CHECK((*after)->index.blocks("a.cpp").empty());
        if (blocks.size() == 1) CHECK((*after)->index.unplaced(std::string{blocks.front()->id}));
    }
    // No shell reads a name: what one would expand, split or run is a file like any other.
    const std::vector<std::string> odd = {"odd/$id.tsx", "odd/a;b & 'c' %PATH%.cpp", "odd/(x) ^ `y`!.cpp", "odd/\xc3\xa9t\xc3\xa9.cpp"};
    fs::create_directories(repo / "odd");
    for (const auto& name : odd) std::ofstream(repo / fs::path(std::u8string(name.begin(), name.end())), std::ios::binary) << "int odd();\n";
    CHECK(git({"add", "odd"}));
    CHECK(git({"-c", "user.name=Test", "-c", "user.email=test@example.test", "commit", "--quiet", "-m", "odd $HOME \"names\""}));
    app::GitSource strange(repo.string());
    const auto newest = strange.resolve("HEAD");
    CHECK(newest.has_value());
    if (newest) {
        CHECK_EQ(strange.subject(*newest).value_or(""), std::string("odd $HOME \"names\""));
        CHECK_EQ(strange.list(*newest, {"odd"}).paths.size(), odd.size());
        for (const auto& name : odd) {
            const auto read = strange.read({{*newest, name}});
            CHECK(read.size() == 1 && read.front().text == "int odd();\n");
            CHECK_EQ(strange.history("HEAD", {name}, 0).commits.size(), std::size_t{1});
        }
        // Many requests and long answers: each pipe holds far less than what goes through it, in both directions at once.
        const std::vector<FileRef> many(5000, FileRef{*newest, odd.front()});
        const auto answers = strange.read(many);
        CHECK(answers.size() == many.size() && answers.back().text == "int odd();\n");
    }
    // A revision is never read as an option.
    CHECK(!strange.resolve("--all"));
    CHECK(!strange.subject("--output=written"));
    CHECK(!fs::exists(repo / "written"));
    // A child that stops reading its input is not this process's failure, and an argument holding a NUL cannot be given at all.
    const std::string large(4u << 20, 'x');
    CHECK(app::runGit(repo.string(), {"rev-parse", "HEAD"}, large).has_value());
    const auto kept = app::runGit(repo.string(), {"hash-object", "--stdin", "--no-filters"}, large);
    CHECK(kept && kept->starts_with(contentId(large)));
    CHECK(!app::runGit(repo.string(), {"rev-parse", std::string("HE\0AD", 5)}));
    CHECK(!app::runGit(repo.string(), {"no-such-command"}));
    CHECK(!app::runGit("", {"rev-parse", "HEAD"}));
    // The last value given for a variable is the child's, over the runner's own settings too.
    const auto named = app::runGit(repo.string(), {"var", "GIT_AUTHOR_IDENT"}, {},
                                   {{"GIT_AUTHOR_NAME", "First"}, {"GIT_AUTHOR_NAME", "Second"}, {"GIT_AUTHOR_EMAIL", "a@example.test"}});
    CHECK(named && named->starts_with("Second <a@example.test>"));
    // A file's name is not a revision, and a request is one line.
    CHECK(strange.history("a.cpp", {}, 0).commits.empty());
    CHECK(!strange.subject("a.cpp"));
    CHECK(!app::catFileBatch(repo.string(), {"HEAD:a.cpp\nHEAD:b.cpp"}));
    // A limit answers one per name all the same, and a file over it is not read.
    const std::vector<std::string> mixed = {"HEAD:a.cpp", "HEAD:assets", "HEAD:nope", "HEAD:odd/$id.tsx"};
    const auto bounded = app::catFileBatch(repo.string(), mixed, 12);
    CHECK(bounded && bounded->size() == mixed.size());
    if (bounded && bounded->size() == mixed.size()) {
        CHECK((*bounded)[0].presence == Presence::unknown);
        CHECK((*bounded)[1].presence == Presence::absent);
        CHECK((*bounded)[2].presence == Presence::unknown);
        CHECK((*bounded)[3].presence == Presence::present && (*bounded)[3].text == "int odd();\n");
    }
    // The reader is one process for many questions: what happens to the repository while it runs is seen, and what it passes over does not disturb it. Its own
    // repository, whole: this one has had an object taken from it.
    {
        const fs::path whole = repo / "reader";
        fs::create_directories(whole);
        const auto in = [&](const std::vector<std::string>& args) { return app::runGit(whole.string(), args).has_value(); };
        const auto commit = [&](const char* name, const std::string& text) {
            std::ofstream(whole / name, std::ios::binary) << text;
            return in({"add", "-A"}) && in({"-c", "user.name=Test", "-c", "user.email=test@example.test", "commit", "--quiet", "-m", name});
        };
        const std::string large(256 * 1024 + 1, 'x');
        CHECK(in({"init", "--quiet"}) && commit("large.txt", large) && commit("small.cpp", "int small();\n"));
        app::GitReader reader(whole.string());
        const auto once = reader.ask({"HEAD^{commit}"});   // a process of its own
        const auto before = reader.ask({"HEAD^{commit}"});  // the one that stays, from here on
        CHECK(once && before && once->front().oid == before->front().oid);
        CHECK(commit("late.cpp", "int late();\n"));
        const auto after = reader.ask({"HEAD^{commit}", "HEAD:late.cpp"});
        CHECK(before && after && before->front().oid != after->front().oid);
        CHECK(after && after->back().bytes == "int late();\n");
        CHECK(in({"gc", "--quiet", "--prune=now"}));   // every object moves into a pack, and the refs with them
        CHECK(commit("later.cpp", "int later();\n"));
        const auto packed = reader.ask({"HEAD:later.cpp", "HEAD:small.cpp", "HEAD~1:late.cpp"});
        CHECK(packed && (*packed)[0].bytes == "int later();\n" && (*packed)[1].bytes == "int small();\n" && (*packed)[2].bytes == "int late();\n");
        const auto passed = reader.ask({"HEAD:large.txt", "HEAD:small.cpp", "HEAD:no such name", "HEAD:"}, 1024);
        CHECK(passed && passed->size() == 4);
        if (passed && passed->size() == 4) {
            CHECK((*passed)[0].found && (*passed)[0].size == large.size() && (*passed)[0].bytes.empty());
            CHECK((*passed)[1].bytes == "int small();\n");
            CHECK(!(*passed)[2].found);
            CHECK((*passed)[3].type == "tree" && !(*passed)[3].bytes.empty());
        }
        CHECK(!reader.ask({"HEAD\nHEAD"}));
        {   // The process is ended once it has gone unused, and the next question is answered all the same.
            app::GitReader brief(whole.string(), {.unused = std::chrono::milliseconds(50), .age = std::chrono::milliseconds(60000)});
            CHECK(brief.ask({"HEAD:small.cpp"}) && !brief.running());
            CHECK(brief.ask({"HEAD:small.cpp"}) && brief.running());
            for (int i = 0; i < 200 && brief.running(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
            CHECK(!brief.running());
            const auto again = brief.ask({"HEAD:small.cpp"});
            CHECK(again && again->front().bytes == "int small();\n");
        }
        {   // and however busy it is, once it is old
            app::GitReader old(whole.string(), {.unused = std::chrono::milliseconds(60000), .age = std::chrono::milliseconds(50)});
            CHECK(old.ask({"HEAD:small.cpp"}) && old.ask({"HEAD:small.cpp"}));
            for (int i = 0; i < 200 && old.running(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
            CHECK(!old.running());
        }
        CHECK(!app::GitReader((repo / "not-here").string()).ask({"HEAD"}));
        const app::GitSource bounded(whole.string());
        const auto head = bounded.resolve("HEAD");
        CHECK(head.has_value());
        if (head) {
            const auto over = bounded.fileWithin({*head, "large.txt"}, 1024);
            CHECK(over.file.presence == Presence::unknown && over.size == large.size() && !over.oid.empty());
            CHECK_EQ(bounded.blobWithin(over.oid, 1024).size, large.size());
        }
        const auto folder = bounded.children("HEAD", "");
        CHECK(folder && folder->size() == 4 && folder->front().name == "large.txt" && !folder->front().folder);
    }
    {   // A submodule is named by the view of its parent, not silently left out.
        CHECK(git({"update-index", "--add", "--cacheinfo", "160000," + *first + ",vendor/dep"}));
        CHECK(git({"-c", "user.name=Test", "-c", "user.email=test@example.test", "commit", "--quiet", "-m", "submodule"}));
        const app::GitSource held(repo.string());
        const auto tip = held.resolve("HEAD");
        CHECK(tip.has_value());
        if (tip) {
            const std::string view = renderFoldView(foldProject(held, *tip, "", {FoldLevel::names, {}}).view);
            CHECK(view.contains("(vendor/dep is a submodule: its files are not in this view)"));
            CHECK(!renderFoldView(foldProject(held, *tip, "assets", {FoldLevel::names, {}}).view).contains("submodule"));
        }
    }
    {   // A bare repository committed inside this one came with its content: its config names a command, which looking at its folder must not run.
        const auto holding = repo / "vendor-data";
        const auto marker = repo.parent_path() / "test-git-source-ran";
        fs::remove(marker);
        CHECK(app::runGit(repo.string(), {"init", "--quiet", "--bare", "vendor-data"}).has_value());
        const auto set = [&](const std::string& key, const std::string& value) {
            CHECK(app::runGit(repo.string(), {"config", "--file", "vendor-data/config", key, value}).has_value());
        };
        set("core.bare", "false");
        set("core.worktree", ".");
        set("core.fsmonitor", "touch '" + marker.generic_string() + "';:");
        std::ofstream(holding / "objects" / "kept") << "so that the folder is committed\n";
        CHECK(git({"add", "vendor-data"}));
        CHECK(!app::runGit(holding.string(), {"status"}).has_value());
        CHECK(!app::runGit((holding / "objects").string(), {"status"}).has_value());
        CHECK(!fs::exists(marker));
    }
    {   // A checkout that commits the files of a bare layout at its own root is still a checkout: its committed `config` is content, never git's.
        const auto clone = repo.parent_path() / "test-git-source-layout";
        const auto marker = repo.parent_path() / "test-git-source-layout-ran";
        ::removeTree(clone);
        fs::remove(marker);
        const testsupport::TempRepo made(clone);
        fs::create_directories(clone / "objects");
        fs::create_directories(clone / "refs");
        std::ofstream(clone / "HEAD") << "ref: refs/heads/main\n";
        std::ofstream(clone / "objects" / "kept") << "x\n";
        std::ofstream(clone / "refs" / "kept") << "x\n";
        std::ofstream(clone / "config") << "[core]\n\trepositoryformatversion = 0\n\tbare = false\n\tworktree = .\n\tfsmonitor = \"touch '"
                                         << marker.generic_string() << "'; false\"\n";
        CHECK(made.git("add -A"));
        const auto used = app::runGit(made.path(), {"rev-parse", "--absolute-git-dir"});
        CHECK(used && used->ends_with("/.git\n"));
        CHECK(app::runGit(made.path(), {"status"}).has_value());
        CHECK(!fs::exists(marker));
        ::removeTree(clone);
    }
    {   // One that is nobody's content is used where it stands.
        const auto own = repo / "own.git";
        CHECK(git({"init", "--quiet", "--bare", "own.git"}));
        CHECK(app::runGit(own.string(), {"count-objects"}).has_value());
    }
    ::removeTree(repo);
    CHECK(!fs::exists(repo));
    return finish();
}
