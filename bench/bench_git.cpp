// What the app asks git, on each backend (docs/TESTING.md "Performance"). A group is one question: its rows go through the classes the app uses, with the
// command line and (in a build with it: the `libgit2` preset) in process, against a hand-written libgit2 reference that is the least the answer can cost.
// The repository is generated here from the seeded corpus, in the system's temporary directory, so the rows measure git and our use of it, not a volume.
#include "bench/corpus.hpp"
#include "browse_session.hpp"
#include "document_editor.hpp"
#include "sub0canvas/content_id.hpp"
#include "treesitter_engine.hpp"
#include "git_ref_log.hpp"
#include "git_source.hpp"
#include "worktree_tip.hpp"

#include "bench_runner.hpp"
#include <sub0platform/file.hpp>

#ifdef SUB0CANVAS_HAS_LIBGIT2
#include <git2.h>
#endif

#ifndef _WIN32
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#endif

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <map>
#include <print>
#include <string>
#include <vector>

extern "C" const TSLanguage* tree_sitter_cpp(void);

namespace {

using namespace sub0canvas;
namespace fs = std::filesystem;

constexpr std::size_t kCommits = 100;   ///< after the first, each a few edits of the corpus's edit stream
constexpr std::size_t kBatchFiles = 100;

void require(bool ok, const char* what)
{
    if (ok) return;
    std::println(stderr, "git benchmark: {}", what);
    std::exit(2);
}

/// A working tree with history, three review streams and nothing uncommitted but one edit.
/// The 200-line file the edit rows change, its first line saying which change it holds.
std::string editText(std::uint64_t change)
{
    std::string text = std::format("// {}\n", change);
    for (int line = 2; line <= 200; ++line) text += std::format("int value{}() {{ return {}; }}\n", line, line);
    return text;
}

struct Repository
{
    fs::path root;
    std::string head, folder, file, fileId;
    /// C++ files of about 3,000 lines, each differing by a line: more than the parses the engine holds, so that opening them in turn is always a first open.
    static constexpr std::size_t kLarge = detail::syntax::RecentParses::slots + 2;
    std::string large[kLarge], largeId[kLarge], largeText;
    std::vector<FileRef> batch;

    Repository()
    {
        root = fs::temp_directory_path() / std::format("sub0canvas-bench-git-{}", std::chrono::steady_clock::now().time_since_epoch().count());
        fs::create_directories(root);
        require(app::runGit(root.string(), {"init", "--quiet"}).has_value(), "git init");
        // The edit rows name the file by the bytes they committed, which Git for Windows would otherwise check out with other line endings.
        require(app::runGit(root.string(), {"config", "core.autocrlf", "false"}).has_value(), "git config");

        const auto corpus = bench::generateCorpus({.seed = 3, .targetLines = 20'000});
        require(corpus.has_value(), "the corpus");
        std::string stream;
        const auto put = [&](const std::string& path, const std::string& text) {
            stream += std::format("M 100644 inline {}\ndata {}\n", path, text.size());
            stream += text;
            stream += '\n';
        };
        const auto commit = [&](std::size_t n) {
            stream += std::format("commit refs/heads/bench\ncommitter bench <bench@example.test> {} +0000\ndata 1\nc\n", 1'700'000'000 + n);
        };
        commit(0);
        for (const auto& [path, text] : corpus->files) put(path, text);
        for (const auto& [path, text] : corpus->files) {
            if (std::ranges::count(largeText, '\n') >= 3'000) break;
            if (path.ends_with(".cpp")) largeText += text;
        }
        for (std::size_t i = 0; i < kLarge; ++i) {
            large[i] = std::format("served/large{}.cpp", i);
            put(large[i], largeText + std::format("int other{}();\n", i));
        }
        put("zz/edit.cpp", editText(0));
        bench::EditStream edits(*corpus, 11);
        for (std::size_t n = 1; n <= kCommits; ++n) {
            commit(n);
            for (const auto& change : edits.next().changes) {
                if (change.text) put(change.path, *change.text);
                else stream += std::format("D {}\n", change.path);
            }
        }
        for (const char* writer : {"person_2fa", "person_2fb", "agent_2fc"})
            stream += std::format("reset refs/sub0canvas/main/c-bench/{}\nfrom refs/heads/bench\n\n", writer);
        require(app::runGit(root.string(), {"fast-import", "--quiet"}, stream).has_value(), "fast-import");
        require(app::runGit(root.string(), {"symbolic-ref", "HEAD", "refs/heads/bench"}).has_value()
                    && app::runGit(root.string(), {"reset", "--hard", "--quiet"}).has_value(),
                "the working tree");

        const app::GitSource git(root.string());
        head = git.resolve("HEAD").value_or("");
        require(!head.empty(), "HEAD");
        // The folder with the most files, and its first.
        const Listing listing = git.list(head, {});
        std::map<std::string, std::size_t> folders;
        for (const auto& path : listing.paths)
            if (const auto slash = path.rfind('/'); slash != std::string::npos) ++folders[path.substr(0, slash)];
        require(!folders.empty(), "a folder");
        folder = std::ranges::max_element(folders, {}, [](const auto& f) { return f.second; })->first;
        const auto children = git.children(head, folder);
        require(children.has_value(), "the folder's entries");
        for (const auto& entry : *children)
            if (!entry.folder) { file = folder + "/" + entry.name; fileId = entry.oid; break; }
        require(!file.empty(), "a file");
        for (const auto& entry : git.children(head, "served").value_or(std::vector<app::GitEntry>{}))
            for (std::size_t i = 0; i < kLarge; ++i)
                if ("served/" + entry.name == large[i]) largeId[i] = entry.oid;
        require(std::ranges::none_of(largeId, [](const std::string& id) { return id.empty(); }), "the large files");
        for (const auto& path : listing.paths) {
            if (batch.size() == kBatchFiles) break;
            batch.push_back({head, path});
        }
    }
    ~Repository()
    {
        std::error_code error;
        fs::remove_all(root, error);   // git's objects are read-only: left behind where that stops the removal
    }
    Repository(const Repository&) = delete;
    Repository& operator=(const Repository&) = delete;
};

const Repository& repository()
{
    static const Repository made;
    return made;
}

#ifdef SUB0CANVAS_HAS_LIBGIT2
/// The hand-written side: libgit2 called directly, no checks beyond what makes the answer an answer.
struct Native
{
    git_repository* repo = nullptr;
    git_oid head{};

    explicit Native(const Repository& r)
    {
        git_libgit2_init();
        git_libgit2_opts(GIT_OPT_ENABLE_STRICT_HASH_VERIFICATION, 0);   // as the app's adapter reads
        require(git_repository_open_ext(&repo, r.root.string().c_str(), 0, nullptr) == 0, "libgit2 open");
        require(git_reference_name_to_id(&head, repo, "HEAD") == 0, "libgit2 HEAD");
    }
    ~Native()
    {
        git_repository_free(repo);
        git_libgit2_shutdown();
    }
    Native(const Native&) = delete;
    Native& operator=(const Native&) = delete;

    [[nodiscard]] std::size_t list(const std::string& spec) const
    {
        git_object* tree = nullptr;
        if (git_revparse_single(&tree, repo, spec.c_str()) != 0) return 0;
        std::size_t bytes = 0;
        const auto* t = reinterpret_cast<git_tree*>(tree);
        for (std::size_t i = 0; i < git_tree_entrycount(t); ++i) bytes += std::string(git_tree_entry_name(git_tree_entry_byindex(t, i))).size();
        git_object_free(tree);
        return bytes;
    }
    [[nodiscard]] std::string blob(const std::string& hex) const
    {
        git_oid id{};
        git_blob* b = nullptr;
        if (git_oid_fromstr(&id, hex.c_str()) != 0 || git_blob_lookup(&b, repo, &id) != 0) return {};
        std::string text(static_cast<const char*>(git_blob_rawcontent(b)), static_cast<std::size_t>(git_blob_rawsize(b)));
        git_blob_free(b);
        return text;
    }
    [[nodiscard]] std::size_t status(const char* path) const
    {
        git_status_options o = GIT_STATUS_OPTIONS_INIT;
        o.flags = GIT_STATUS_OPT_INCLUDE_UNTRACKED | GIT_STATUS_OPT_RECURSE_UNTRACKED_DIRS | GIT_STATUS_OPT_EXCLUDE_SUBMODULES;
        char* one = const_cast<char*>(path);
        if (path) {
            o.flags |= GIT_STATUS_OPT_DISABLE_PATHSPEC_MATCH;
            o.pathspec = {&one, 1};
        }
        git_status_list* list = nullptr;
        if (git_status_list_new(&list, repo, &o) != 0) return ~std::size_t{0};
        const std::size_t n = git_status_list_entrycount(list);
        git_status_list_free(list);
        return n;
    }
    [[nodiscard]] std::size_t refs(const char* glob) const
    {
        git_reference_iterator* it = nullptr;
        if (git_reference_iterator_glob_new(&it, repo, glob) != 0) return 0;
        const char* name = nullptr;
        std::size_t n = 0;
        git_oid id{};
        while (git_reference_next_name(&name, it) == 0) n += git_reference_name_to_id(&id, repo, name) == 0;
        git_reference_iterator_free(it);
        return n;
    }
    /// The first-parent commits that changed `scope`, each with its changes there; renames and copies are looked for where a commit adds a file.
    [[nodiscard]] std::size_t log(const std::string& scope) const
    {
        git_revwalk* walk = nullptr;
        git_revwalk_new(&walk, repo);
        git_revwalk_simplify_first_parent(walk);
        git_revwalk_push(walk, &head);
        git_oid id{};
        std::size_t changes = 0;
        while (git_revwalk_next(&id, walk) == 0) {
            git_commit *commit = nullptr, *parent = nullptr;
            git_tree *tree = nullptr, *before = nullptr;
            git_commit_lookup(&commit, repo, &id);
            git_commit_tree(&tree, commit);
            if (git_commit_parentcount(commit) > 0 && git_commit_parent(&parent, commit, 0) == 0) git_commit_tree(&before, parent);
            const auto entryId = [&](const git_tree* t) {
                git_oid found{};
                git_tree_entry* entry = nullptr;
                if (t && git_tree_entry_bypath(&entry, t, scope.c_str()) == 0) found = *git_tree_entry_id(entry);
                git_tree_entry_free(entry);
                return found;
            };
            const git_oid now = entryId(tree), was = entryId(before);
            if (!git_oid_equal(&now, &was)) {
                git_diff* diff = nullptr;
                git_diff_tree_to_tree(&diff, repo, before, tree, nullptr);
                bool added = false;
                for (std::size_t i = 0; i < git_diff_num_deltas(diff); ++i) added = added || git_diff_get_delta(diff, i)->status == GIT_DELTA_ADDED;
                if (added) {
                    git_diff_find_options find = GIT_DIFF_FIND_OPTIONS_INIT;
                    find.flags = GIT_DIFF_FIND_RENAMES | GIT_DIFF_FIND_COPIES;
                    find.rename_limit = 32767;
                    git_diff_find_similar(diff, &find);
                }
                for (std::size_t i = 0; i < git_diff_num_deltas(diff); ++i)
                    changes += std::string_view(git_diff_get_delta(diff, i)->new_file.path).starts_with(scope);
                git_diff_free(diff);
            }
            git_tree_free(tree);
            git_tree_free(before);
            git_commit_free(commit);
            git_commit_free(parent);
        }
        git_revwalk_free(walk);
        return changes;
    }
};

const Native& native()
{
    static const Native opened(repository());
    return opened;
}
#endif

/// The app's Git source on one backend.
const app::GitSource& source(app::GitAccess access)
{
    static const app::GitSource cli(repository().root.string(), app::GitAccess::cli);
    if (access == app::GitAccess::cli) return cli;
    static const app::GitSource library(repository().root.string(), app::GitAccess::libgit2);
    require(library.hasNativeAccess(), "the libgit2 backend did not open the repository");
    return library;
}

struct Backend
{
    const char* name;
    app::GitAccess access;
};

constexpr Backend kBackends[] = {
    {"cli", app::GitAccess::cli},
#ifdef SUB0CANVAS_HAS_LIBGIT2
    {"libgit2", app::GitAccess::libgit2},
#endif
};

#ifndef _WIN32
/// `git cat-file --batch` kept running and asked one object at a time: the least a blob can cost through git's command line, without starting it each time.
class OpenReader
{
public:
    explicit OpenReader(const std::string& repo)
    {
        int requests[2], answers[2];
        require(::pipe(requests) == 0 && ::pipe(answers) == 0, "pipes");
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_adddup2(&actions, requests[0], 0);
        posix_spawn_file_actions_adddup2(&actions, answers[1], 1);
        for (const int end : {requests[0], requests[1], answers[0], answers[1]}) posix_spawn_file_actions_addclose(&actions, end);
        std::vector<std::string> words{"git", "-C", repo, "cat-file", "--batch"};
        std::vector<char*> argv;
        for (auto& word : words) argv.push_back(word.data());
        argv.push_back(nullptr);
        require(posix_spawnp(&child_, "git", &actions, nullptr, argv.data(), environ) == 0, "git cat-file");
        posix_spawn_file_actions_destroy(&actions);
        ::close(requests[0]);
        ::close(answers[1]);
        to_ = requests[1];
        from_ = ::fdopen(answers[0], "r");
        require(from_ != nullptr, "the reader's answers");
    }
    ~OpenReader()
    {
        ::close(to_);   // its input ends, so it does
        std::fclose(from_);
        ::waitpid(child_, nullptr, 0);
    }
    OpenReader(const OpenReader&) = delete;
    OpenReader& operator=(const OpenReader&) = delete;

    std::size_t blob(const std::string& id)
    {
        send(id + "\n");
        return answer();
    }

    /// Every id asked before the first answer is read: a few KiB, which the pipe to git holds.
    std::size_t blobs(const std::vector<std::string>& ids)
    {
        std::string requests;
        for (const std::string& id : ids) requests.append(id).push_back('\n');
        send(requests);
        std::size_t bytes = 0;
        for (std::size_t i = 0; i < ids.size(); ++i) bytes += answer();
        return bytes;
    }

private:
    void send(const std::string& requests)
    {
        require(::write(to_, requests.data(), requests.size()) == static_cast<ssize_t>(requests.size()), "a request");
    }

    std::size_t answer()
    {
        char header[128];
        require(std::fgets(header, sizeof header, from_) != nullptr, "an answer");
        const char* size = std::strrchr(header, ' ');
        require(size != nullptr, "the answer's size");
        text_.resize(std::strtoull(size + 1, nullptr, 10) + 1);   // the body, then one newline
        require(std::fread(text_.data(), 1, text_.size(), from_) == text_.size(), "the answer's body");
        return text_.size() - 1;
    }

    pid_t child_ = -1;
    int to_ = -1;
    std::FILE* from_ = nullptr;
    std::string text_;
};
#endif

#if defined(SUB0CANVAS_HAS_LIBGIT2) || !defined(_WIN32)   // else neither 100-file reference is built
/// The blob ids of the files the 100-file rows read.
const std::vector<std::string>& batchIds()
{
    static const std::vector<std::string> ids = [] {
        const app::GitSource& listed = source(app::GitAccess::cli);
        std::vector<std::string> found;
        for (const FileRef& ref : repository().batch) {
            const auto slash = ref.path.rfind('/');
            const auto children = listed.children(ref.revision, slash == std::string::npos ? "" : ref.path.substr(0, slash));
            for (const auto& entry : children.value_or(std::vector<app::GitEntry>{}))
                if (entry.name == ref.path.substr(slash + 1)) found.push_back(entry.oid);
        }
        require(found.size() == repository().batch.size(), "an id for every file");
        return found;
    }();
    return ids;
}
#endif

}  // namespace

void gitBenchmarks(sub0bench::BenchRunner& runner)
{
    ankerl::nanobench::Bench& bench = runner.bench();
    bench.warmup(1).epochs(7).minEpochIterations(3);
    // Making the repository is outside every timed operation.
    const auto row = [&](const std::string& name, auto&& body) {
        runner.setup(name.c_str(), [] { (void)repository(); });
        runner.run(name.c_str(), body);
    };
    const auto done = [](auto&& value) { ankerl::nanobench::doNotOptimizeAway(value); };

#ifdef SUB0CANVAS_HAS_LIBGIT2
    row("git resolve HEAD, hand-written libgit2", [&] {
        git_oid id{};
        done(git_reference_name_to_id(&id, native().repo, "HEAD"));
    });
    row("git list a folder, hand-written libgit2", [&] { done(native().list(repository().head + ":" + repository().folder)); });
    row("git read a file, hand-written libgit2", [&] { done(native().blob(repository().fileId)); });
    row("git read 100 files, hand-written libgit2", [&] {
        std::size_t bytes = 0;
        for (const std::string& id : batchIds()) bytes += native().blob(id).size();
        done(bytes);
    });
    row("git log of a folder, hand-written libgit2", [&] { done(native().log(repository().folder)); });
    row("git worktree status of a file, hand-written libgit2", [&] { done(native().status(repository().file.c_str())); });
    row("git worktree status of the tree, hand-written libgit2", [&] { done(native().status(nullptr)); });
    row("git review stream tips, hand-written libgit2", [&] { done(native().refs("refs/sub0canvas/main/*")); });
#endif

    for (const Backend backend : kBackends) {
        const auto named = [&](const char* group, const char* call) { return std::format("{}, {} {}", group, call, backend.name); };
        const app::GitAccess access = backend.access;
        row(named("git resolve HEAD", "GitSource()"), [&, access] {
            // A source remembers what it resolved, so each answer is a new source's first.
            const app::GitSource fresh(repository().root.string(), access);
            done(fresh.resolve("HEAD"));
        });
        row(named("git list a folder", "children()"), [&, access] { done(source(access).children(repository().head, repository().folder)); });
        row(named("git read a file", "blob()"), [&, access] { done(source(access).blob(repository().fileId)); });
        row(named("git read 100 files", "read()"), [&, access] { done(source(access).read(repository().batch)); });
    }
#ifndef _WIN32
    row("git kept-open reader, one file from cat-file --batch", [&] {
        static OpenReader reader(repository().root.string());
        done(reader.blob(repository().fileId));
    });
#ifndef SUB0CANVAS_HAS_LIBGIT2   // there the group's hand-written row is libgit2's, and a group has one
    row("git read 100 files, hand-written cat-file by id", [&] {
        static OpenReader reader(repository().root.string());
        done(reader.blobs(batchIds()));
    });
#endif
#endif
    // Opening a file in the viewer for the first time: read it and outline it, against the least an outline needs, one parse of the same bytes.
    row("git served file of 3000 lines, hand-written tree-sitter parse", [&] {
        const auto tree = detail::syntax::parse(detail::syntax::parserFor(tree_sitter_cpp()).get(), repository().largeText);
        done(ts_node_named_child_count(ts_tree_root_node(tree.get())));
    });
    for (const Backend backend : kBackends) {
        const app::GitAccess access = backend.access;
        row(std::format("git served file of 3000 lines, BrowseSession::fileAt() {}", backend.name), [&, access] {
            static std::map<app::GitAccess, io::BrowseSession> sessions;
            auto at = sessions.find(access);
            if (at == sessions.end()) {
                auto opened = io::BrowseSession::open(repository().root.string(), "HEAD", access);
                require(opened.has_value(), "the browse session");
                at = sessions.emplace(access, std::move(*opened)).first;
            }
            static std::size_t turn = 0;
            const std::size_t which = turn++ % Repository::kLarge;
            const io::BrowseFile file = at->second.fileAt(repository().large[which], repository().largeId[which]);
            require(file.status == io::BrowseFileStatus::text && !file.blocks.empty(), "the served file");
            done(file.blocks.size());
        });
    }

    // Answered by the command line alone today: the reference says what an in-process answer would cost.
    row("git log of a folder, history() cli", [&] {
        const History history = source(app::GitAccess::cli).history(repository().head, {repository().folder}, 0);
        require(!history.commits.empty(), "no history");
        done(history.commits.size());
    });
    row("git worktree status of a file, WorktreeTip cli", [&] {
        static const auto tip = app::WorktreeTip::open(repository().root.string());
        require(tip != nullptr && tip->refresh(repository().file), "the working tree");
        done(tip->entry(repository().file));
    });
    row("git worktree status of the tree, WorktreeTip cli", [&] {
        static const auto tip = app::WorktreeTip::open(repository().root.string());
        require(tip != nullptr && tip->refresh(), "the working tree");
        done(tip->head());
    });
    row("git review stream tips, GitRefLog cli", [&] {
        const app::GitRefLog log(repository().root.string(), "refs/sub0canvas/main");
        const auto tips = log.tips();
        require(tips && tips->size() == 3, "three streams");
        done(tips->size());
    });

    // One edit as `serve` takes it (`prepare`, then `edit`: recorded in the review log, then written), against the least git that keeps what the log
    // keeps (the record and the two texts) on a ref that only moves forwards: one `fast-import`, and a write of the file.
    row("git edit a file, hand-written fast-import and write", [&] {
        static std::uint64_t n = 0;
        const std::string before = editText(n), after = editText(n + 1);
        std::string stream = std::format("commit refs/bench/edit\ncommitter bench <bench@example.test> {} +0000\ndata 1\nc\n", 1'700'000'000 + n);
        if (n++ > 0) stream += "from refs/bench/edit^0\n";
        for (const auto& [name, text] : {std::pair<const char*, const std::string&>{"record", after.substr(0, 400)}, {"before", before}, {"after", after}})
            stream += std::format("M 100644 inline {}\ndata {}\n{}\n", name, text.size(), text);
        require(app::runGit(repository().root.string(), {"fast-import", "--quiet"}, stream).has_value(), "fast-import");
        require(sub0platform::writeFileAtomic(repository().root / "zz" / "written.cpp", after, true).has_value(), "the write");
    });
    row("git edit a file, DocumentEditor cli", [&] {
        static Instant clock = 1'700'000'000;
        static int names = 0;
        static CommandGate gate({}, [] { return std::format("n{}", ++names); });
        static app::DocumentEditor editor({repository().root.string(), "agent/bench", "edits", [] { return clock; }});   // main's streams here are branch tips, not batches
        static std::uint64_t n = 0;
        clock += 61;   // past the gate's rate window
        const std::string id = std::format("bench-edit-{:012}", n);
        const CommandAsked asked = editor.bound("bench", id, id);
        const auto allowed = editor.prepare(gate, asked);
        require(allowed.has_value(), "the confirmation");
        const auto answer = editor.edit(gate, asked, allowed->name,
                                        {"zz/edit.cpp", contentId(editText(n)), {{TextChange::Kind::replaceLines, 1, 1, {}, std::format("// {}", n + 1)}}});
        require(answer.has_value() && answer->written, "the edit");
        ++n;
    });
}
