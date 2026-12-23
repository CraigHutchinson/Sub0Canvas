// The git DocumentSource (git_source.hpp): process runner, one git command per question, output parsed by the library.
#include "git_source.hpp"
#include "git_reader.hpp"
#include <sub0canvas/content_id.hpp>

#include <sub0platform/process.hpp>
#include <charconv>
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

namespace sub0canvas::app {

namespace {

namespace gp = sub0canvas::gitplumbing;

void append(std::vector<std::string>& args, std::vector<std::string> more)
{
    args.insert(args.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
}

/// Whether `directory` is a bare repository that may be used where it stands. A checkout (it holds `.git`) never is, whatever files of a bare layout it
/// commits beside it. One whose files the surrounding repository tracks came with that repository's
/// content, and its `config` names commands git would run: it is left to `safe.bareRepository`, which refuses it (`gitProcess`).
bool ownBareRepository(const std::string& directory)
{
    namespace fs = std::filesystem;
    std::error_code error;
    const fs::path at = fs::canonical(fs::path(std::u8string(directory.begin(), directory.end())), error);
    if (error || at.filename() == ".git" || !fs::is_regular_file(at / "HEAD", error) || !fs::is_directory(at / "objects", error)) return false;
    if (fs::exists(fs::symlink_status(at / ".git", error))) return false;
    for (fs::path up = at.parent_path();; up = up.parent_path()) {
        if (fs::exists(up / ".git", error)) {
            const auto text = [](const fs::path& path) {
                const auto name = path.generic_u8string();
                return std::string(name.begin(), name.end());
            };
            const auto tracked = runGit(text(up), {"--literal-pathspecs", "ls-files", "-z", "--", text(at.lexically_relative(up))});
            return tracked && tracked->empty();
        }
        if (up == up.parent_path()) return true;
    }
}

}  // namespace

bool revisionName(const std::string& value)
{
    return !value.empty() && !value.starts_with('-') && value.find_first_of(std::string_view("\r\n\0", 3)) == std::string::npos;
}

std::expected<std::vector<FileText>, std::string> catFileBatch(const std::string& repo, const std::vector<std::string>& names, std::size_t maxBytes)
{
    if (names.empty()) return std::vector<FileText>{};
    std::string requests;
    for (const auto& name : names) {
        if (name.find_first_of("\r\n") != std::string::npos) return std::unexpected("git cat-file: a name holds a line break");
        requests += name + "\n";
    }
    if (maxBytes != kAnySize) {
        // Sizes are asked first, so a large object never enters this process.
        const auto checked = runGit(repo, {"cat-file", "--batch-check"}, requests);
        if (!checked) return std::unexpected("git cat-file failed");
        std::vector<FileText> out(names.size());   // every answer starts unknown
        std::vector<std::string> ids;
        std::vector<std::size_t> at;
        std::string_view left = *checked;
        for (std::size_t i = 0; i < names.size(); ++i) {
            const auto end = left.find('\n');
            if (end == std::string_view::npos) return std::unexpected("git cat-file: fewer answers than names");
            const std::string_view line = left.substr(0, end);
            left.remove_prefix(end + 1);
            const auto header = gp::parseCatFileHeader(line);
            if (!header || !header->found) continue;
            if (header->type != "blob") out[i] = FileText::missing();
            else if (header->size <= maxBytes) {
                ids.emplace_back(header->oid);
                at.push_back(i);
            }
        }
        auto texts = catFileBatch(repo, ids, kAnySize);
        if (!texts) return std::unexpected(texts.error());
        for (std::size_t k = 0; k < at.size(); ++k) out[at[k]] = std::move((*texts)[k]);
        return out;
    }
    const auto raw = runGit(repo, {"cat-file", "--batch"}, requests);
    if (!raw) return std::unexpected("git cat-file failed");
    auto parsed = gp::parseCatFileBatch(*raw, names.size());
    if (!parsed) return std::unexpected("git cat-file: " + parsed.error());
    return std::move(*parsed);
}

std::vector<std::string> pathspecArgs(const Scope& scope)
{
    if (scope.empty()) return {};
    std::vector<std::string> out{"--"};
    out.insert(out.end(), scope.begin(), scope.end());
    return out;
}

std::optional<std::string> runGit(const std::string& repo, const std::vector<std::string>& args, std::string_view input, const GitEnvironment& environment)
{
    // The rename limit is git's maximum: above git's default of 1000 files a large commit silently skips rename detection and every moved file looks
    // like a delete plus an add, which breaks block identity across the move.
    if (repo.empty()) return std::nullopt;   // `-C ""` would work on whatever holds this process's directory
    std::vector<std::string> arguments{"-C", repo, "-c", "diff.renameLimit=32767"};
    if (ownBareRepository(repo)) arguments.push_back("--git-dir=.");
    arguments.insert(arguments.end(), args.begin(), args.end());
    auto spec = gitProcess(std::move(arguments));
    spec.stdinFrom = std::string{input};   // an empty one when there is none, never this process's
    spec.environment.set.insert(spec.environment.set.end(), environment.begin(), environment.end());
    auto ran = sub0platform::runCaptured(spec, {.maxBytes = sub0platform::CaptureOptions::unlimited});
    if (!ran || !ran->status.exited() || ran->status.code != 0) return std::nullopt;
    return std::move(ran->output);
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

    BoundedText blobWithin(const git_oid& oid, std::size_t maxBytes) const
    {
        git_odb* rawOdb = nullptr;
        if (git_repository_odb(&rawOdb, repo.get()) != 0) return {};
        const GitPtr<git_odb, git_odb_free> odb(rawOdb, git_odb_free);
        std::size_t size = 0;
        git_object_t type = GIT_OBJECT_INVALID;
        if (git_odb_read_header(&size, &type, odb.get(), &oid) != 0 || type != GIT_OBJECT_BLOB) return {};
        char hex[GIT_OID_SHA1_HEXSIZE + 1];
        git_oid_tostr(hex, sizeof(hex), &oid);
        if (size > maxBytes) return {FileText::unknown(), size, hex};
        auto text = blob(oid);
        return {std::move(text), size, hex};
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

GitSource::GitSource(std::string repo, GitAccess access) : repo_(std::move(repo)), reader_(std::make_shared<GitReader>(repo_))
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
    if (!revisionName(revision) || folder.find_first_of("\r\n") != std::string::npos) return std::nullopt;
    std::optional<std::vector<GitEntry>> out;
#ifdef SUB0CANVAS_HAS_LIBGIT2
    if (native_) out = native_->children(revision, folder);
    else
#endif
    {
        const auto tree = ask("reader folder " + revision + ":" + folder, {revision + ":" + folder});
        if (!tree || !tree->front().found || tree->front().type != "tree") return std::nullopt;
        const auto entries = gp::parseTreeObject(tree->front().bytes, tree->front().oid.size() / 2);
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

FileText GitSource::blob(const std::string& oid) const { return blobWithin(oid, kAnySize).file; }

BoundedText GitSource::blobWithin(const std::string& oid, std::size_t maxBytes) const
{
    if ((oid.size() != 40 && oid.size() != 64) || oid.find_first_not_of("0123456789abcdef") != std::string::npos)
        return {};
#ifdef SUB0CANVAS_HAS_LIBGIT2
    if (native_) {
        git_oid id{};
        if (git_oid_fromstr(&id, oid.c_str()) != 0) return {};
        return native_->blobWithin(id, maxBytes);
    }
#endif
    auto answers = ask("cat-file --batch", {oid}, maxBytes);
    if (!answers) return {};
    auto& object = answers->front();
    if (!object.found || object.type != "blob") return {};
    if (object.size > maxBytes) return {FileText::unknown(), object.size, oid};
    return {FileText::known(std::move(object.bytes)), object.size, oid};
}

BoundedText GitSource::fileWithin(const FileRef& ref, std::size_t maxBytes) const
{
#ifdef SUB0CANVAS_HAS_LIBGIT2
    if (native_) {
        // libgit2 reads a path whole; its callers' trees are listed first, so this is the rare way in.
        auto text = std::move(native_->read({ref}).front());
        const std::size_t size = text.text.size();
        std::string id = text.presence == Presence::present ? contentId(text.text) : std::string{};
        if (size > maxBytes) return {FileText::unknown(), size, std::move(id)};
        return {std::move(text), size, std::move(id)};
    }
#endif
    if (ref.revision.find_first_of("\r\n:") != std::string::npos || ref.path.find_first_of("\r\n") != std::string::npos) return {};
    auto answers = ask("cat-file --batch", {ref.revision + ":" + ref.path}, maxBytes);
    if (!answers) return {};
    auto& object = answers->front();
    // `cat-file` says "missing" both for a path the revision lacks and for an object this clone does not hold; the tree tells them apart.
    if (!object.found) return {lacks(ref) ? FileText::missing() : FileText::unknown(), 0, {}};
    if (object.type != "blob") return {FileText::missing(), 0, {}};
    if (object.size > maxBytes) return {FileText::unknown(), object.size, std::move(object.oid)};
    return {FileText::known(std::move(object.bytes)), object.size, std::move(object.oid)};
}

std::optional<std::vector<GitObject>> GitSource::ask(std::string traced, const std::vector<std::string>& names, std::size_t maxBytes) const
{
    record(std::move(traced));
    return reader_->ask(names, maxBytes);
}

std::optional<std::string> GitSource::run(std::vector<std::string> args, std::string_view input) const
{
    std::string asked = args.front();
    for (std::size_t i = 1; i < args.size(); ++i) asked += " " + args[i];
    record(std::move(asked));
    args.insert(args.begin(), "--literal-pathspecs");
    return runGit(repo_, args, input);
}

void GitSource::record(std::string asked) const
{
    ++asked_;
    if (keeping_) commands_.push_back(std::move(asked));
}

bool GitSource::shallow() const
{
    if (shallow_) return *shallow_;
    const auto answer = run({"rev-parse", "--is-shallow-repository"});
    shallow_ = answer && answer->starts_with("true");
    if (*shallow_) {
        if (const auto where = run({"rev-parse", "--git-path", "shallow"})) {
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
    if (!revisionName(to)) return out;
    const auto command = [&](std::initializer_list<const char*> renames) {
        std::vector<std::string> args{"log", "--first-parent", "--diff-merges=first-parent"};
        args.insert(args.end(), renames.begin(), renames.end());
        args.insert(args.end(), {"--name-status", "-z", std::format("--format={}", gp::kLogFormat)});
        if (limit != 0) args.insert(args.end(), {"-n", std::to_string(limit)});
        args.push_back(to);
        if (scope.empty()) args.push_back("--");   // `to` is a revision, never a file of that name
        else append(args, pathspecArgs(scope));
        return args;
    };
    // Rename and copy detection need both blobs: where one is missing (a partial clone) git fails, and the history is asked again without it, so that a
    // missing object costs the rename, never the view (A20).
    auto raw = run(command({"-M", "-C"}));
    if (!raw) raw = run(command({"--no-renames"}));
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
    if (!revisionName(parent) || !revisionName(revision)) return std::nullopt;
    auto raw = run({"diff-tree", "-r", "-M", "-C", "--name-status", "-z", parent, revision, "--"});
    if (!raw) raw = run({"diff-tree", "-r", "--no-renames", "--name-status", "-z", parent, revision, "--"});
    if (!raw) return std::nullopt;
    auto parsed = gp::parseNameStatus(*raw);
    if (!parsed) return std::nullopt;
    return std::move(*parsed);
}

bool GitSource::lacks(const FileRef& ref) const
{
    if (!revisionName(ref.revision) || ref.path.empty()) return false;
    std::vector<std::string> args{"ls-tree", "-z", ref.revision};
    append(args, pathspecArgs({ref.path}));
    const auto raw = run(std::move(args));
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
    std::vector<std::string> names;
    std::vector<std::size_t> at;              // the position in `refs` of each request actually sent
    for (std::size_t i = 0; i < refs.size(); ++i) {
        // A request is one line, and its revision ends at the first colon.
        if (refs[i].revision.find_first_of(std::string_view("\r\n:\0", 4)) != std::string::npos
            || refs[i].path.find_first_of(std::string_view("\r\n\0", 3)) != std::string::npos)
            continue;
        names.push_back(refs[i].revision + ":" + refs[i].path);
        at.push_back(i);
    }
    if (names.empty()) return out;
    auto answers = ask("cat-file --batch", names);
    if (!answers) return out;
    for (std::size_t k = 0; k < at.size(); ++k) {
        auto& object = (*answers)[k];
        auto& text = out[at[k]];
        if (!object.found) text = lacks(refs[at[k]]) ? FileText::missing() : FileText::unknown();
        else text = object.type == "blob" ? FileText::known(std::move(object.bytes)) : FileText::missing();
    }
    return out;
}

Listing GitSource::list(const std::string& revision, const Scope& scope) const
{
    if (!revisionName(revision)) return {};
    std::vector<std::string> args{"ls-tree", "-r", "-z", revision};
    append(args, pathspecArgs(scope));
    const auto raw = run(std::move(args));
    if (!raw) return {};
    const auto entries = gp::parseTree(*raw);
    if (!entries) return {};
    Listing l;
    l.known = true;
    l.paths = gp::documentPaths(*entries);
    for (const auto& entry : *entries)
        if (entry.type == "commit") l.notes.emplace(entry.path, "(" + entry.path + " is a submodule: its files are not in this view)");
    return l;
}

std::optional<std::string> GitSource::subject(const std::string& revision) const
{
    if (!revisionName(revision)) return std::nullopt;
    auto raw = run({"show", "-s", "--format=%s", revision, "--"});
    if (!raw) return std::nullopt;
    while (!raw->empty() && (raw->back() == '\n' || raw->back() == '\r')) raw->pop_back();
    return raw;
}

std::optional<std::string> GitSource::resolve(const std::string& name) const
{
    if (!revisionName(name)) return std::nullopt;
    if (verifiedCommits_.contains(name)) return name;
#ifdef SUB0CANVAS_HAS_LIBGIT2
    if (native_) {
        if (auto id = native_->resolve(name)) {
            verifiedCommits_.insert(*id);
            return id;
        }
    }
#endif
    std::optional<std::string> id;
    if (auto answers = ask("reader commit " + name, {name + "^{commit}"}); answers && answers->front().found && answers->front().type == "commit")
        id = std::move(answers->front().oid);
    if (id) verifiedCommits_.insert(*id);   // refs, abbreviations and misses can change between calls
    return id;
}

}  // namespace sub0canvas::app
