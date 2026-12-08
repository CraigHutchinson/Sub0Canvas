#include "worktree_tip.hpp"

#include "sub0canvas/content_id.hpp"
#include "document_config.hpp"

#include <algorithm>
#include <filesystem>
#include <format>

namespace sub0canvas::app {
namespace {

namespace fs = std::filesystem;

constexpr std::size_t kKeptFolders = 256;

std::string trimmedLine(std::string text)
{
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
    return text;
}

struct Status
{
    std::string head;
    WorktreeChanges changed;
};

/// `HEAD` and the changes against it, from one `git status`. nullopt: git could not say, or there is no commit.
std::optional<Status> statusOf(const std::string& repo, const std::string& root, std::vector<std::string> args, const std::vector<std::string>& pathspec)
{
    args.insert(args.end(), {"status", "--porcelain=v2", "-z", "--branch", "--no-ahead-behind", "--untracked-files=all", "--no-renames"});
    args.insert(args.end(), pathspec.begin(), pathspec.end());
    const auto raw = runGit(repo, args);
    if (!raw) return std::nullopt;
    Status out;
    std::map<std::string, bool, std::less<>> inHead;   // by path: whether `HEAD` has it
    for (std::size_t at = 0; at < raw->size();) {
        const std::size_t end = std::min(raw->find('\0', at), raw->size());
        std::string_view record = std::string_view(*raw).substr(at, end - at);
        at = end + 1;
        constexpr std::string_view kOid = "# branch.oid ";
        if (record.starts_with(kOid)) { out.head = record.substr(kOid.size()); continue; }
        // `1 XY sub mH mI mW hH hI path`, `u XY sub m1 m2 m3 mW h1 h2 h3 path` (stage 2 is `HEAD`'s side), `? path`.
        const std::size_t fields = record.starts_with("1 ") ? 8 : record.starts_with("u ") ? 10 : record.starts_with("? ") ? 1 : 0;
        if (fields == 0) continue;
        const std::size_t modeAt = fields == 8 ? 3 : 4;
        std::string_view mode;
        for (std::size_t field = 0; field < fields; ++field) {
            const std::size_t space = record.find(' ');
            if (space == std::string_view::npos) { record = {}; break; }
            if (field == modeAt && fields > 1) mode = record.substr(0, space);
            record.remove_prefix(space + 1);
        }
        if (record.empty() || record.ends_with('/')) continue;   // a nested repository is listed as a folder: it is not part of this one
        // A path may have two records (deleted in the index, present untracked).
        bool& had = inHead[std::string(record)];
        had = had || (!mode.empty() && mode != "000000");
    }
    if (out.head.empty() || out.head.starts_with('(')) return std::nullopt;   // `(initial)`
    const FileSystemSource files(fs::path(std::u8string(root.begin(), root.end())));
    for (const auto& [path, had] : inHead) {
        const bool here = files.stat(path).presence != Presence::absent;
        if (here) out.changed.emplace(path, had ? ChangeKind::modified : ChangeKind::added);
        else if (had) out.changed.emplace(path, ChangeKind::deleted);
    }
    return out;
}

/// Whether `path` is `scope` or inside it.
bool within(std::string_view path, std::string_view scope)
{
    return scope.empty() || (path.starts_with(scope) && (path.size() == scope.size() || path[scope.size()] == '/'));
}

}  // namespace

std::optional<WorktreeChanges> worktreeChanges(const std::string& repo, const std::string& root, const std::vector<std::string>& pathspec)
{
    auto status = statusOf(repo, root, {}, pathspec);
    if (!status) return std::nullopt;
    return std::move(status->changed);
}

WorktreeTip::WorktreeTip(std::string root, GitSource git)
    : root_(std::move(root)), git_(std::move(git)), files_(fs::path(std::u8string(root_.begin(), root_.end())))
{
}

std::unique_ptr<WorktreeTip> WorktreeTip::open(const std::string& repo, GitAccess access)
{
    const auto top = runGit(repo, {"rev-parse", "--show-toplevel"});
    if (!top) return nullptr;
    const std::string root = trimmedLine(*top);
    GitSource git(root, access);
    if (access == GitAccess::libgit2 && !git.hasNativeAccess()) return nullptr;
    std::unique_ptr<WorktreeTip> tip(new WorktreeTip(root, std::move(git)));
    if (!tip->refresh(kDocumentConfigPath)) return nullptr;   // whether there is a commit, without looking at the whole tree
    return tip;
}

bool WorktreeTip::refresh(std::string_view path)
{
    state_ = {};
    return !state(path).failed;
}

const std::string& WorktreeTip::head() const
{
    return state_.read.empty() && !state_.failed ? state().head : state_.head;
}

const WorktreeTip::State& WorktreeTip::state(std::string_view path) const
{
    if (state_.failed) return state_;
    for (const std::string& read : state_.read)
        if (within(path, read)) return state_;
    std::string scope(path);
    auto status = statusOf(root_, root_, {"--literal-pathspecs"}, scope.empty() ? std::vector<std::string>{} : pathspecArgs({scope}));
    ++statusReads_;
    if (!status && !scope.empty()) {   // git refuses some names as a pathspec (one outside the tree): the whole tree says it too
        scope.clear();
        status = statusOf(root_, root_, {}, {});
        ++statusReads_;
    }
    if (status && !state_.head.empty() && state_.head != status->head) state_ = {};   // someone committed in between: what was read is of the old tip
    if (!status) {
        state_ = {};
        state_.failed = true;
        return state_;
    }
    state_.head = std::move(status->head);
    std::erase_if(state_.changed, [&](const auto& change) { return within(change.first, scope); });
    state_.changed.merge(status->changed);
    state_.read.insert(std::move(scope));
    return state_;
}

bool WorktreeTip::changed(std::string_view path) const { return state(path).changed.contains(path); }

std::string WorktreeTip::idOf(std::string_view path) const
{
    const FileStat now = files_.stat(path);
    if (now.presence != Presence::present) return {};
    if (now.size > kMaxShownBytes) return std::format("unread-{}-{}", now.size, now.modified);
    const FileText read = text(path);
    return read.presence == Presence::present ? contentId(read.text) : std::string{};
}

FileText WorktreeTip::text(std::string_view path) const { return files_.read({{kWorktreeRevision, std::string(path)}}).front(); }

const std::optional<std::vector<GitEntry>>& WorktreeTip::committed(const std::string& head, const std::string& folder) const
{
    if (committedAt_ != head || committed_.size() >= kKeptFolders) {
        committed_.clear();
        committedAt_ = head;
    }
    if (const auto at = committed_.find(folder); at != committed_.end()) return at->second;
    return committed_.emplace(folder, git_.children(head, folder)).first->second;
}

std::optional<std::vector<GitEntry>> WorktreeTip::children(const std::string& folder) const { return merged(folder, {}); }

std::optional<GitEntry> WorktreeTip::entry(std::string_view path) const
{
    const auto slash = path.rfind('/');
    const std::string folder(slash == path.npos ? std::string_view{} : path.substr(0, slash));
    auto found = merged(folder, path.substr(slash == path.npos ? 0 : slash + 1));
    if (!found || found->empty()) return std::nullopt;
    return std::move(found->front());
}

std::optional<std::vector<GitEntry>> WorktreeTip::merged(const std::string& folder, std::string_view only) const
{
    const std::string prefix = folder.empty() ? std::string{} : folder + "/";
    const std::string scope = only.empty() ? folder : prefix + std::string(only);
    const State& s = state(scope);
    if (s.failed) return std::nullopt;
    const auto& listed = committed(s.head, folder);
    std::map<std::string, GitEntry, std::less<>> entries;
    bool present = listed.has_value();
    if (listed)
        for (const GitEntry& entry : *listed)
            if (only.empty() || entry.name == only) entries.emplace(entry.name, entry);
    const std::string from = prefix + std::string(only);
    for (auto it = s.changed.lower_bound(from); it != s.changed.end() && it->first.starts_with(from); ++it) {
        const std::string_view rest = std::string_view(it->first).substr(prefix.size());
        const auto slash = rest.find('/');
        const std::string name(rest.substr(0, slash));
        if (!only.empty() && name != only) continue;
        if (slash != std::string_view::npos) {
            // Something under a folder changed: the folder is there if the directory is.
            std::error_code error;
            const std::string inner = prefix + name;
            if (fs::is_directory(fs::symlink_status(fs::path(std::u8string(root_.begin(), root_.end())) / std::u8string(inner.begin(), inner.end()), error))) {
                present = true;
                const auto [at, added] = entries.try_emplace(name, GitEntry{name, {}, true});
                if (!added && !at->second.folder) at->second = {name, {}, true};
            } else if (const auto at = entries.find(name); at != entries.end() && at->second.folder) {
                entries.erase(at);
            }
            continue;
        }
        std::string id = it->second == ChangeKind::deleted ? std::string{} : idOf(it->first);
        if (!id.empty()) {
            present = true;
            entries.insert_or_assign(name, GitEntry{name, std::move(id), false});
        } else if (const auto at = entries.find(name); at != entries.end() && !at->second.folder) {
            entries.erase(at);
        }
    }
    if (!present) return std::nullopt;
    std::vector<GitEntry> out;
    out.reserve(entries.size());
    for (auto& [name, entry] : entries) out.push_back(std::move(entry));
    return out;
}

std::vector<PathChange> WorktreeTip::changesIn(const Scope& scope) const
{
    const State& s = state();
    std::vector<PathChange> out;
    std::map<std::string, std::string> gone;   // content id of a deleted file, to its path
    for (const auto& [path, kind] : s.changed) {
        if (kind != ChangeKind::deleted || !inScope(scope, path)) continue;
        const auto before = git_.read({{s.head, path}}).front();
        if (before.presence == Presence::present) gone.emplace(contentId(before.text), path);
    }
    std::map<std::string, bool, std::less<>> renamed;
    for (const auto& [path, kind] : s.changed) {
        if (kind == ChangeKind::deleted || !inScope(scope, path)) continue;
        if (kind == ChangeKind::added && !gone.empty() && files_.stat(path).size <= kMaxShownBytes) {   // a larger file is not read to look for its old name
            const FileText now = text(path);
            if (const auto from = now.presence == Presence::present ? gone.find(contentId(now.text)) : gone.end(); from != gone.end()) {
                out.push_back({ChangeKind::renamed, path, from->second, 100});
                renamed.emplace(from->second, true);
                gone.erase(from);
                continue;
            }
        }
        out.push_back({kind, path, {}, 0});
    }
    for (const auto& [path, kind] : s.changed)
        if (kind == ChangeKind::deleted && inScope(scope, path) && !renamed.contains(path)) out.push_back({kind, path, {}, 0});
    return out;
}

History WorktreeTip::history(const std::string& to, const Scope& scope, std::size_t limit) const
{
    if (to != kWorktreeRevision) return git_.history(to, scope, limit);
    const State& s = state();
    if (s.failed) return {};
    auto changed = changesIn(scope);
    if (changed.empty()) return git_.history(s.head, scope, limit);
    History out;
    if (limit != 1) out = git_.history(s.head, scope, limit == 0 ? 0 : limit - 1);
    Commit tip;
    tip.info.id = kWorktreeRevision;
    tip.info.parents = {s.head};
    tip.info.message = "uncommitted";
    tip.changes = std::move(changed);
    out.commits.insert(out.commits.begin(), std::move(tip));
    return out;
}

std::optional<std::vector<PathChange>> WorktreeTip::changes(const std::string& parent, const std::string& revision) const
{
    if (revision != kWorktreeRevision) return git_.changes(parent, revision);
    if (parent != state().head) return std::nullopt;
    return changesIn({});
}

std::vector<FileText> WorktreeTip::read(const std::vector<FileRef>& refs) const
{
    std::vector<FileRef> committed;
    std::vector<std::size_t> at;
    std::vector<FileText> out(refs.size());
    for (std::size_t i = 0; i < refs.size(); ++i) {
        if (refs[i].revision != kWorktreeRevision) {
            committed.push_back(refs[i]);
            at.push_back(i);
        } else if (changed(refs[i].path)) {
            out[i] = text(refs[i].path);
        } else {
            committed.push_back({state().head, refs[i].path});   // unchanged, or not part of the worktree at all (an ignored file)
            at.push_back(i);
        }
    }
    auto texts = committed.empty() ? std::vector<FileText>{} : git_.read(committed);
    for (std::size_t k = 0; k < texts.size(); ++k) {
        // An unchanged file reads as it is on disk, which a checkout that converts line endings makes differ from the committed bytes.
        if (refs[at[k]].revision == kWorktreeRevision && texts[k].presence == Presence::present) texts[k] = text(refs[at[k]].path);
        out[at[k]] = std::move(texts[k]);
    }
    return out;
}

Listing WorktreeTip::list(const std::string& revision, const Scope& scope) const
{
    if (revision != kWorktreeRevision) return git_.list(revision, scope);
    const State& s = state();
    Listing out = git_.list(s.head, scope);
    if (!out.known) return out;
    std::vector<std::string> paths;
    for (auto& path : out.paths)
        if (const auto at = s.changed.find(path); at == s.changed.end() || at->second != ChangeKind::deleted) paths.push_back(std::move(path));
    for (const auto& [path, kind] : s.changed)
        if (kind == ChangeKind::added && inScope(scope, path)) paths.push_back(path);
    std::ranges::sort(paths);
    paths.erase(std::ranges::unique(paths).begin(), paths.end());
    out.paths = std::move(paths);
    return out;
}

std::optional<std::string> WorktreeTip::resolve(const std::string& name) const
{
    return name == kWorktreeRevision ? std::optional<std::string>(kWorktreeRevision) : git_.resolve(name);
}

}  // namespace sub0canvas::app
