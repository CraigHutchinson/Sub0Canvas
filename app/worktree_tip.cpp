#include "worktree_tip.hpp"

#include "sub0canvas/content_id.hpp"

#include <algorithm>
#include <filesystem>

namespace sub0canvas::app {
namespace {

namespace fs = std::filesystem;

std::string trimmedLine(std::string text)
{
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
    return text;
}

}  // namespace

std::optional<WorktreeChanges> worktreeChanges(const std::string& repo, const std::string& root, const std::string& pathspec)
{
    const auto status = runGit(repo, "status --porcelain -z --untracked-files=all --no-renames" + pathspec);
    if (!status) return std::nullopt;
    std::map<std::string, bool, std::less<>> inHead;   // by path: whether `HEAD` has it
    for (std::size_t at = 0; at < status->size();) {
        const std::size_t end = std::min(status->find('\0', at), status->size());
        const auto record = std::string_view(*status).substr(at, end - at);
        at = end + 1;
        if (record.size() < 4 || record.ends_with('/')) continue;   // a nested repository is listed as a folder: it is not part of this one
        // The index column says it: `A` and `?` are paths `HEAD` lacks. A path may have two records (deleted in the index, present untracked).
        bool& had = inHead[std::string(record.substr(3))];
        had = had || (record[0] != 'A' && record[0] != '?');
    }
    const FileSystemSource files(fs::path(std::u8string(root.begin(), root.end())));
    WorktreeChanges out;
    for (const auto& [path, had] : inHead) {
        const bool here = files.read({{kWorktreeRevision, path}}).front().presence != Presence::absent;
        if (here) out.emplace(path, had ? ChangeKind::modified : ChangeKind::added);
        else if (had) out.emplace(path, ChangeKind::deleted);
    }
    return out;
}

WorktreeTip::WorktreeTip(std::string root, GitSource git)
    : root_(std::move(root)), git_(std::move(git)), files_(fs::path(std::u8string(root_.begin(), root_.end())))
{
}

std::unique_ptr<WorktreeTip> WorktreeTip::open(const std::string& repo, GitAccess access)
{
    const auto top = runGit(repo, "rev-parse --show-toplevel");
    if (!top) return nullptr;
    const std::string root = trimmedLine(*top);
    GitSource git(root, access);
    if (access == GitAccess::libgit2 && !git.hasNativeAccess()) return nullptr;
    std::unique_ptr<WorktreeTip> tip(new WorktreeTip(root, std::move(git)));
    if (!tip->refresh()) return nullptr;
    return tip;
}

bool WorktreeTip::refresh()
{
    state_.reset();
    return !state().head.empty();
}

const std::string& WorktreeTip::head() const { return state().head; }

const WorktreeTip::State& WorktreeTip::state() const
{
    if (state_) return *state_;
    State& s = state_.emplace();
    // `HEAD` itself, not the source's cached answer: it moves when someone commits.
    const auto head = runGit(root_, "rev-parse --verify --quiet HEAD");
    auto changed = head ? worktreeChanges(root_, root_) : std::nullopt;
    statusReads_ += 2;
    if (!changed) return s;
    s.head = trimmedLine(*head);
    s.changed = std::move(*changed);
    return s;
}

bool WorktreeTip::changed(std::string_view path) const { return state().changed.contains(path); }

FileText WorktreeTip::text(std::string_view path) const { return files_.read({{kWorktreeRevision, std::string(path)}}).front(); }

std::optional<std::vector<GitEntry>> WorktreeTip::children(const std::string& folder) const
{
    const State& s = state();
    if (s.head.empty()) return std::nullopt;
    auto committed = git_.children(s.head, folder);
    std::map<std::string, GitEntry, std::less<>> entries;
    if (committed)
        for (auto& entry : *committed) entries.emplace(entry.name, std::move(entry));
    const std::string prefix = folder.empty() ? std::string{} : folder + "/";
    bool present = committed.has_value();
    for (auto it = s.changed.lower_bound(prefix); it != s.changed.end() && it->first.starts_with(prefix); ++it) {
        const std::string_view rest = std::string_view(it->first).substr(prefix.size());
        const auto slash = rest.find('/');
        const std::string name(rest.substr(0, slash));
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
        const FileText now = it->second == ChangeKind::deleted ? FileText::missing() : text(it->first);
        if (now.presence == Presence::present) {
            present = true;
            entries.insert_or_assign(name, GitEntry{name, contentId(now.text), false});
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
        if (kind == ChangeKind::added && !gone.empty()) {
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
    if (s.head.empty()) return {};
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
