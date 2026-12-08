// The git DocumentSource (git_source.hpp): process runner, one git command per question, output parsed by the library.
#include "git_source.hpp"
#include "temp_file.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>

#ifdef SUB0CANVAS_HAS_LIBGIT2
#include <git2.h>
#endif

#ifdef _WIN32
#define popen _popen
#define pclose _pclose
#endif

namespace sub0canvas::app {

namespace {

namespace gp = sub0canvas::gitplumbing;

std::string quote(const std::string& s) { return "\"" + s + "\""; }

constexpr std::size_t kBatch = 2000;   ///< objects per `cat-file --batch` process

/// What git sets to say which repository, index or object store a child works on.
constexpr const char* kRepositoryVariables[] = {"GIT_DIR",        "GIT_WORK_TREE",        "GIT_INDEX_FILE",
                                                "GIT_PREFIX",     "GIT_COMMON_DIR",       "GIT_OBJECT_DIRECTORY",
                                                "GIT_NAMESPACE",  "GIT_ALTERNATE_OBJECT_DIRECTORIES"};

}  // namespace

bool shellSafe(const std::string& s)
{
    // A backslash last would take the closing quote with it; `sh` also makes one of two.
#ifndef _WIN32
    if (s.contains("\\\\")) return false;
#endif
    return !s.empty() && !s.ends_with('\\') && s.find_first_of("\"'`$;&|<>^%!\r\n") == std::string::npos;
}

std::expected<std::vector<FileText>, std::string> catFileBatch(const std::string& repo, const std::vector<std::string>& names)
{
    std::string requests;
    for (const auto& name : names) requests += name + "\n";
    const TempFile list(requests);
    if (!list.ok()) return std::unexpected("cannot write a temporary file");
    const auto raw = runGit(repo, "cat-file --batch", list.path());
    if (!raw) return std::unexpected("git cat-file failed");
    auto parsed = gp::parseCatFileBatch(*raw, names.size());
    if (!parsed) return std::unexpected("git cat-file: " + parsed.error());
    return std::move(*parsed);
}

std::optional<std::string> pathspecArgs(const Scope& scope)
{
    if (scope.empty()) return std::string{};
    std::string out = " --";
    for (const auto& p : scope) {
        if (!shellSafe(p)) return std::nullopt;
        out += " " + quote(p);
    }
    return out;
}

std::optional<std::string> runGit(const std::string& repo, const std::string& args, const std::string& stdinFile, const GitEnvironment& environment)
{
    // The rename limit is git's maximum: above git's default of 1000 files a large commit silently skips rename detection and every moved file looks
    // like a delete plus an add, which breaks block identity across the move.
    if (!shellSafe(repo) || (!stdinFile.empty() && !shellSafe(stdinFile))) return std::nullopt;
    // Constrain the child only. A native host may have its own Git subprocesses.
    // `repo` alone says which repository: a git hook, or a tool run from one, exports GIT_DIR and friends, which would win over `-C` and send a ref write
    // into another repository. `unset` and an empty `set` take them away from the child.
#ifdef _WIN32
    std::string cmd;
    for (const char* name : kRepositoryVariables) cmd += std::format("set \"{}=\" & ", name);   // `&`: unsetting an unset name reports failure
    cmd += R"(set "GIT_NO_LAZY_FETCH=1" && set "GIT_TERMINAL_PROMPT=0" && set "GIT_OPTIONAL_LOCKS=0" && )";
#else
    std::string cmd = "unset";
    for (const char* name : kRepositoryVariables) cmd += std::format(" {}", name);
    cmd += "; GIT_NO_LAZY_FETCH=1 GIT_TERMINAL_PROMPT=0 GIT_OPTIONAL_LOCKS=0 ";
#endif
    for (const auto& [name, value] : environment) {
        if (!shellSafe(name) || !shellSafe(value)) return std::nullopt;
#ifdef _WIN32
        cmd += "set " + quote(name + "=" + value) + " && ";
#else
        cmd += name + "=" + quote(value) + " ";
#endif
    }
    cmd += "git -C " + quote(repo) + " -c diff.renameLimit=32767 " + args;
    if (!stdinFile.empty()) cmd += " < " + quote(stdinFile);
#ifdef _WIN32
    FILE* p = popen(cmd.c_str(), "rb");   // binary: no CRLF translation of blob bytes
#else
    FILE* p = popen(cmd.c_str(), "r");    // glibc's popen refuses "rb" (EINVAL); POSIX streams do not translate anyway
#endif
    if (!p) return std::nullopt;
    std::string out;
    char buf[65536];
    for (std::size_t n; (n = std::fread(buf, 1, sizeof buf, p)) > 0;) out.append(buf, n);
    if (pclose(p) != 0) return std::nullopt;
    return out;
}

#ifdef SUB0CANVAS_HAS_LIBGIT2
namespace {

template<class T, void (*Free)(T*)>
using GitPtr = std::unique_ptr<T, decltype(Free)>;

struct GitRuntime {
    bool ready = git_libgit2_init() > 0;
    GitRuntime()
    {
        // libgit2 hashes every object it reads unless told not to, which more than doubles a batch of reads (`git read 100 files` in the benchmark). The
        // command line backend does not, and checking a repository is `git fsck`'s work. The setting is the process's: a host linking this copy shares it.
        if (ready) git_libgit2_opts(GIT_OPT_ENABLE_STRICT_HASH_VERIFICATION, 0);
    }
    ~GitRuntime() { if (ready) git_libgit2_shutdown(); }
};

}  // namespace

struct GitSource::NativeGit {
    explicit NativeGit(git_repository* repository) : repo(repository, git_repository_free) {}

    std::optional<std::string> resolve(const std::string& revision) const
    {
        git_object* raw = nullptr;
        if (git_revparse_single(&raw, repo.get(), (revision + "^{commit}").c_str()) != 0) return std::nullopt;
        const GitPtr<git_object, git_object_free> object(raw, git_object_free);
        char oid[GIT_OID_SHA1_HEXSIZE + 1];
        git_oid_tostr(oid, sizeof(oid), git_object_id(object.get()));
        return std::string(oid);
    }

    const git_tree* root(const std::string& revision)
    {
        if (tree && treeRevision == revision) return tree.get();
        git_oid oid{};
        const bool pinned = revision.size() == GIT_OID_SHA1_HEXSIZE && git_oid_fromstr(&oid, revision.c_str()) == 0;
        git_object* rawObject = nullptr;
        if (!pinned && git_revparse_single(&rawObject, repo.get(), (revision + "^{commit}").c_str()) != 0) return nullptr;
        const GitPtr<git_object, git_object_free> object(rawObject, git_object_free);
        git_commit* rawCommit = nullptr;
        if (git_commit_lookup(&rawCommit, repo.get(), pinned ? &oid : git_object_id(object.get())) != 0) return nullptr;
        const GitPtr<git_commit, git_commit_free> commit(rawCommit, git_commit_free);
        git_tree* rawTree = nullptr;
        if (git_commit_tree(&rawTree, commit.get()) != 0) return nullptr;
        tree.reset(rawTree);
        treeRevision = pinned ? revision : std::string{};
        return tree.get();
    }

    std::vector<FileText> read(const std::vector<FileRef>& refs)
    {
        std::vector<FileText> out;
        out.reserve(refs.size());
        for (const auto& ref : refs) {
            if (ref.revision.find_first_of("\r\n:") != ref.revision.npos || ref.revision.contains('\0')
                || ref.path.find_first_of("\r\n") != ref.path.npos || ref.path.contains('\0')) {
                out.push_back(FileText::unknown());
                continue;
            }
            const auto* at = root(ref.revision);
            out.push_back(at == nullptr ? FileText::unknown() : file(at, ref.path));
        }
        return out;
    }

    /// Walks the trees one name at a time: a name a tree lacks is absent, while a tree or blob object that cannot be read is unknown.
    FileText file(const git_tree* at, std::string_view path) const
    {
        GitPtr<git_tree, git_tree_free> held(nullptr, git_tree_free);
        for (;;) {
            const auto slash = path.find('/');
            const std::string name(path.substr(0, slash));
            const git_tree_entry* entry = git_tree_entry_byname(at, name.c_str());
            if (entry == nullptr) return FileText::missing();
            const auto type = git_tree_entry_type(entry);
            if (slash == std::string_view::npos) return type == GIT_OBJECT_BLOB ? blob(*git_tree_entry_id(entry)) : FileText::missing();
            if (type != GIT_OBJECT_TREE) return FileText::missing();
            git_tree* below = nullptr;
            if (git_tree_lookup(&below, repo.get(), git_tree_entry_id(entry)) != 0) return FileText::unknown();
            held.reset(below);
            at = below;
            path.remove_prefix(slash + 1);
        }
    }

    FileText blob(const git_oid& oid) const
    {
        git_blob* raw = nullptr;
        if (git_blob_lookup(&raw, repo.get(), &oid) != 0) return FileText::unknown();
        const GitPtr<git_blob, git_blob_free> blob(raw, git_blob_free);
        const auto size = git_blob_rawsize(blob.get());
        if (size == 0) return FileText::known({});
        return FileText::known(std::string(static_cast<const char*>(git_blob_rawcontent(blob.get())), static_cast<std::size_t>(size)));
    }

    std::optional<std::vector<GitEntry>> children(const std::string& revision, const std::string& folder)
    {
        const git_tree* at = root(revision);
        if (!at) return std::nullopt;
        GitPtr<git_tree, git_tree_free> subtree(nullptr, git_tree_free);
        if (!folder.empty()) {
            git_tree_entry* rawEntry = nullptr;
            if (git_tree_entry_bypath(&rawEntry, at, folder.c_str()) != 0) return std::nullopt;
            const GitPtr<git_tree_entry, git_tree_entry_free> entry(rawEntry, git_tree_entry_free);
            if (git_tree_entry_type(entry.get()) != GIT_OBJECT_TREE) return std::nullopt;
            git_tree* raw = nullptr;
            if (git_tree_lookup(&raw, repo.get(), git_tree_entry_id(entry.get())) != 0) return std::nullopt;
            subtree.reset(raw);
            at = subtree.get();
        }
        std::vector<GitEntry> out;
        const auto count = git_tree_entrycount(at);
        out.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            const auto* entry = git_tree_entry_byindex(at, i);
            const auto mode = git_tree_entry_filemode(entry);
            if (mode != GIT_FILEMODE_TREE && mode != GIT_FILEMODE_BLOB && mode != GIT_FILEMODE_BLOB_EXECUTABLE) continue;
            char oid[GIT_OID_SHA1_HEXSIZE + 1];
            git_oid_tostr(oid, sizeof(oid), git_tree_entry_id(entry));
            out.push_back({git_tree_entry_name(entry), oid, mode == GIT_FILEMODE_TREE});
        }
        return out;
    }

    GitPtr<git_repository, git_repository_free> repo;
    GitPtr<git_tree, git_tree_free> tree{nullptr, git_tree_free};
    std::string treeRevision;
};
#endif

GitSource::GitSource(std::string repo, GitAccess access) : repo_(std::move(repo))
{
#ifdef SUB0CANVAS_HAS_LIBGIT2
    if (access == GitAccess::libgit2) {
        static const GitRuntime runtime;
        git_repository* opened = nullptr;
        if (runtime.ready && git_repository_open_ext(&opened, repo_.c_str(), 0, nullptr) == 0) {
            if (git_repository_oid_type(opened) == GIT_OID_SHA1) native_ = std::make_shared<NativeGit>(opened);
            else git_repository_free(opened);
        }
    }
#else
    (void)access;
#endif
}

std::optional<std::vector<GitEntry>> GitSource::children(const std::string& revision, const std::string& folder) const
{
    if (!shellSafe(revision) || (!folder.empty() && !shellSafe(folder))) return std::nullopt;
    std::optional<std::vector<GitEntry>> out;
#ifdef SUB0CANVAS_HAS_LIBGIT2
    if (native_) out = native_->children(revision, folder);
    else
#endif
    {
        const auto raw = run("ls-tree -z " + quote(revision + ":" + folder));
        if (!raw) return std::nullopt;
        const auto entries = gp::parseTree(*raw);
        if (!entries) return std::nullopt;
        out.emplace();
        for (const auto& entry : *entries) {
            if (entry.type == "tree" || entry.mode == "100644" || entry.mode == "100755")
                out->push_back({entry.path, entry.oid, entry.type == "tree"});
        }
    }
    // Git normally supplies name order already. Its directory suffix rule can reorder prefix names.
    if (out && !std::ranges::is_sorted(*out, {}, &GitEntry::name)) std::ranges::sort(*out, {}, &GitEntry::name);
    return out;
}

FileText GitSource::blob(const std::string& oid) const
{
    if ((oid.size() != 40 && oid.size() != 64) || oid.find_first_not_of("0123456789abcdef") != std::string::npos)
        return FileText::unknown();
#ifdef SUB0CANVAS_HAS_LIBGIT2
    if (native_) {
        git_oid id{};
        if (git_oid_fromstr(&id, oid.c_str()) == 0) return native_->blob(id);
        return FileText::unknown();
    }
#endif
    auto raw = run("cat-file blob " + oid);
    return raw ? FileText::known(std::move(*raw)) : FileText::unknown();
}

std::optional<std::string> GitSource::run(const std::string& args, const std::string& stdinFile) const
{
    commands_.push_back(args);
    return runGit(repo_, "--literal-pathspecs " + args, stdinFile);
}

bool GitSource::shallow() const
{
    if (shallow_) return *shallow_;
    const auto answer = run("rev-parse --is-shallow-repository");
    shallow_ = answer && answer->starts_with("true");
    if (*shallow_) {
        if (const auto where = run("rev-parse --git-path shallow")) {
            std::string path = *where;
            while (!path.empty() && (path.back() == '\n' || path.back() == '\r')) path.pop_back();
            std::filesystem::path file(path);
            if (file.is_relative()) file = std::filesystem::path(repo_) / file;
            std::ifstream in(file);
            for (std::string line; std::getline(in, line);) if (!line.empty()) boundary_.insert(line);
        }
    }
    return *shallow_;
}

History GitSource::history(const std::string& to, const Scope& scope, std::size_t limit) const
{
    History out;
    const auto spec = pathspecArgs(scope);
    if (!shellSafe(to) || !spec) return out;
    const auto command = [&](const char* renames) {
        return std::format("log --first-parent --diff-merges=first-parent {} --name-status -z \"--format={}\"{} {}{}", renames, gp::kLogFormat,
                           limit == 0 ? std::string{} : std::format(" -n {}", limit), to, *spec);
    };
    // Rename and copy detection need both blobs: where one is missing (a partial clone) git fails, and the history is asked again without it, so that a
    // missing object costs the rename, never the view (A20).
    auto raw = run(command("-M -C"));
    if (!raw) raw = run(command("--no-renames"));
    if (!raw) return out;
    auto parsed = gp::parseLog(*raw);
    if (!parsed) return out;
    out.commits = std::move(*parsed);
    if (shallow()) {
        const bool limitHit = limit != 0 && out.commits.size() >= limit;
        // A shallow clone's first-parent walk ends at its boundary unless the limit stopped it first: the history is cut there.
        out.cut = !limitHit || (!out.commits.empty() && boundary_.contains(out.commits.back().info.id));
    }
    return out;
}

std::optional<std::vector<PathChange>> GitSource::changes(const std::string& parent, const std::string& revision) const
{
    if (!shellSafe(parent) || !shellSafe(revision)) return std::nullopt;
    auto raw = run(std::format("diff-tree -r -M -C --name-status -z {} {}", parent, revision));
    if (!raw) raw = run(std::format("diff-tree -r --no-renames --name-status -z {} {}", parent, revision));
    if (!raw) return std::nullopt;
    auto parsed = gp::parseNameStatus(*raw);
    if (!parsed) return std::nullopt;
    return std::move(*parsed);
}

bool GitSource::lacks(const FileRef& ref) const
{
    const auto spec = pathspecArgs({ref.path});
    if (!shellSafe(ref.revision) || ref.path.empty() || !spec) return false;
    const auto raw = run(std::format("ls-tree -z {}{}", ref.revision, *spec));
    if (!raw) return false;   // the revision's tree is not here: unknown
    const auto entries = gp::parseTree(*raw);
    return entries && (entries->empty() || entries->front().type == "commit");   // a submodule holds no document
}

std::vector<FileText> GitSource::read(const std::vector<FileRef>& refs) const
{
#ifdef SUB0CANVAS_HAS_LIBGIT2
    if (native_) return native_->read(refs);
#endif
    std::vector<FileText> out(refs.size());   // every answer starts unknown
    for (std::size_t from = 0; from < refs.size(); from += kBatch) {
        const std::size_t to = std::min(refs.size(), from + kBatch);
        std::vector<FileRef> sent;
        std::vector<std::size_t> at;   // the position in `refs` of each request actually sent
        for (std::size_t i = from; i < to; ++i) {
            if (refs[i].revision.find_first_of("\r\n:") != std::string::npos || refs[i].path.find_first_of("\r\n") != std::string::npos) continue;   // cat-file's input is one request per line
            sent.push_back(refs[i]);
            at.push_back(i);
        }
        if (sent.empty()) continue;
        const TempFile list(gp::catFileRequests(sent));
        if (!list.ok()) continue;
        const auto raw = run("cat-file --batch", list.path());
        if (!raw) continue;
        auto texts = gp::parseCatFileBatch(*raw, sent.size());
        if (!texts) continue;
        for (std::size_t k = 0; k < sent.size(); ++k) {
            // `cat-file` says "missing" both for a path the revision lacks and for an object this clone does not hold; the tree tells them apart.
            auto& text = (*texts)[k];
            if (text.presence == Presence::unknown && lacks(sent[k])) text = FileText::missing();
            out[at[k]] = std::move(text);
        }
    }
    return out;
}

Listing GitSource::list(const std::string& revision, const Scope& scope) const
{
    const auto spec = pathspecArgs(scope);
    if (!shellSafe(revision) || !spec) return {};
    const auto raw = run(std::format("ls-tree -r -z {}{}", revision, *spec));
    if (!raw) return {};
    const auto entries = gp::parseTree(*raw);
    if (!entries) return {};
    Listing l;
    l.known = true;
    l.paths = gp::documentPaths(*entries);
    return l;
}

std::optional<std::string> GitSource::subject(const std::string& revision) const
{
    if (!shellSafe(revision)) return std::nullopt;
    auto raw = run(std::format("show -s \"--format=%s\" {}", revision));
    if (!raw) return std::nullopt;
    while (!raw->empty() && (raw->back() == '\n' || raw->back() == '\r')) raw->pop_back();
    return raw;
}

std::optional<std::string> GitSource::resolve(const std::string& name) const
{
    if (!shellSafe(name)) return std::nullopt;
    if (verifiedCommits_.contains(name)) return name;
#ifdef SUB0CANVAS_HAS_LIBGIT2
    if (native_) {
        if (auto id = native_->resolve(name)) {
            verifiedCommits_.insert(*id);
            return id;
        }
    }
#endif
    auto raw = run(std::format("rev-parse --verify --quiet --end-of-options \"{}^{{commit}}\"", name));   // quoted: ^ is cmd.exe's escape character
    std::optional<std::string> id;
    if (raw) {
        while (!raw->empty() && (raw->back() == '\n' || raw->back() == '\r')) raw->pop_back();
        if (!raw->empty()) id = std::move(*raw);
    }
    if (id) verifiedCommits_.insert(*id);   // refs, abbreviations and misses can change between calls
    return id;
}

}  // namespace sub0canvas::app
