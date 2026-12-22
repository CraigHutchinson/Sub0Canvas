// A folded project, folder or file (docs/FOLDING.md 11.2 to 11.6): the listing of a root becomes a tree, the tree is walked in the one total order, and only the
// files shown above their name line are read, as one batch through `foldView`.
#include "sub0canvas/outline.hpp"
#include "fold_floor.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <set>

namespace sub0canvas {
namespace {

struct Node
{
    std::map<std::string, Node, std::less<>> dirs;
    std::set<std::string, std::less<>> files;
    std::size_t filesBelow = 0;
};

/// What the requests of folder `path` say: its own level, its children's, and the level of its whole subtree.
struct FolderSetting
{
    std::optional<FoldLevel> self, children, subtree;
};

std::string trimmed(std::string_view path)
{
    while (!path.empty() && path.back() == '/') path.remove_suffix(1);
    return path == "." ? std::string{} : std::string(path);
}

bool isFolderPath(std::string_view path) { return path.empty() || path == "." || path.back() == '/'; }

std::string joined(std::string_view folder, std::string_view name)
{
    return folder.empty() ? std::string(name) : std::string(folder) + "/" + std::string(name);
}

std::string folderAddress(std::string_view folder) { return folder.empty() ? "./" : std::string(folder) + "/"; }

FoldLevel lower(FoldLevel level, int steps)
{
    return static_cast<FoldLevel>(std::max(0, static_cast<int>(level) - steps));
}

/// A level of a folder's child file, and of its child folder, when no request names the child.
FoldLevel derivedFile(FoldLevel folder) { return folder == FoldLevel::full ? FoldLevel::signatures : lower(folder, 1); }
FoldLevel derivedFolder(FoldLevel folder) { return folder == FoldLevel::full ? FoldLevel::names : std::min(lower(folder, 1), FoldLevel::names); }

struct Shown
{
    std::string path;
    FoldLevel level;
};

/// A row of the answer before the files are read: a finished line, or the place of a shown file.
struct Unit
{
    FoldTreeRole role;
    std::string text, path;
    std::optional<std::size_t> shown;
};

class Planner
{
public:
    Planner(const FoldSpec& spec, std::string revision) : spec_(spec), revision_(std::move(revision)) { readRequests(); }

    std::vector<Unit> units;
    std::vector<Shown> shown;

    void project(const Node& top, const Node& tree, const std::string& rootPath, FoldLevel level)
    {
        folderRoot_ = rootPath;
        folder(top, rootPath, folderLevel(rootPath, level, nullptr, std::nullopt), std::nullopt);
        // An address that names nothing is said, never dropped: the caller would otherwise read the view as if it had been applied.
        for (const auto& path : named_)
            if (!holds(tree, path) && (rootPath.empty() || path.starts_with(rootPath + "/"))) absent(path, path);
            else if (!rootPath.empty() && !path.starts_with(rootPath + "/")) absent(path, path);
        for (const auto& path : folderRequests_)
            if (!exists(tree, path)) absent(path, folderAddress(path));
    }

    void file(std::string_view path, FoldLevel fallback)
    {
        const auto explicitLevel = fileLevels_.find(path);
        showFile(std::string(path), explicitLevel != fileLevels_.end() ? explicitLevel->second : fallback);
    }

    /// The last rows of a view that reached its read limit.
    void finish()
    {
        if (held_ > 0) units.push_back({FoldTreeRole::absent, std::format("({} more files left at their names: one view reads {})", held_, spec_.project.maxRead),
                                        "./", std::nullopt});
    }

    [[nodiscard]] FoldSpec fileSpec() const
    {
        FoldSpec out = spec_;
        out.requests.clear();
        for (const auto& item : shown)
            out.requests.push_back({item.path, item.path, FoldRequestKind::summary, item.level, revision_, std::nullopt, 0, std::nullopt, FoldApply::target});
        // A file left at its name line is listed, not read: its level is already applied, so passing the request on would report it as missing.
        for (const auto& request : spec_.requests)
            if (!isFolderPath(request.path) && !closed_.contains(request.path)) out.requests.push_back(request);
        return out;
    }

private:
    const FoldSpec& spec_;
    std::string revision_;
    std::map<std::string, FolderSetting, std::less<>> folders_;
    std::map<std::string, FoldLevel, std::less<>> fileLevels_;
    std::set<std::string, std::less<>> named_, ancestors_, insideFile_, folderRequests_, closed_;
    std::size_t held_ = 0;
    std::string folderRoot_;

    void readRequests()
    {
        for (const auto& request : spec_.requests) {
            if (isFolderPath(request.path)) {
                const auto key = trimmed(request.path);
                folderRequests_.insert(key);
                markAncestors(key);
                if (request.kind != FoldRequestKind::summary || !request.level) continue;
                auto& setting = folders_[key];
                if (request.apply == FoldApply::children) setting.children = request.level;
                else if (request.apply == FoldApply::subtree) setting.self = setting.subtree = request.level;
                else setting.self = request.level;
                continue;
            }
            named_.insert(request.path);
            markAncestors(request.path);
            const bool wholeFile = request.target.empty() || request.target == request.path;
            if (request.kind == FoldRequestKind::summary && request.level && wholeFile &&
                (request.apply == FoldApply::automatic || request.apply == FoldApply::target)) fileLevels_[request.path] = *request.level;
            else insideFile_.insert(request.path);
        }
    }

    void markAncestors(std::string_view path)
    {
        for (auto at = path.rfind('/'); at != std::string_view::npos && at > 0; at = path.rfind('/', at - 1)) ancestors_.insert(std::string(path.substr(0, at)));
        ancestors_.insert(std::string{});
    }

    void absent(const std::string& path, const std::string& address)
    {
        closed_.insert(path);   // said here, so not passed on to the files
        units.push_back({FoldTreeRole::absent, std::format("({} is not in the view)", address), address, std::nullopt});
    }

    static bool holds(const Node& root, std::string_view path)
    {
        const auto slash = path.rfind('/');
        const Node* at = &root;
        for (auto rest = slash == std::string_view::npos ? std::string_view{} : path.substr(0, slash); !rest.empty();) {
            const auto next = rest.find('/');
            const auto found = at->dirs.find(rest.substr(0, next));
            if (found == at->dirs.end()) return false;
            at = &found->second;
            rest = next == std::string_view::npos ? std::string_view{} : rest.substr(next + 1);
        }
        return at->files.contains(path.substr(slash == std::string_view::npos ? 0 : slash + 1));
    }

    static bool exists(const Node& root, std::string_view path)
    {
        const Node* at = &root;
        while (!path.empty()) {
            const auto slash = path.find('/');
            const auto found = at->dirs.find(path.substr(0, slash));
            if (found == at->dirs.end()) return false;
            at = &found->second;
            path = slash == std::string_view::npos ? std::string_view{} : path.substr(slash + 1);
        }
        return true;
    }

    void showFile(std::string path, FoldLevel level)
    {
        // Something inside the file is asked for: its structure is shown, so that what was asked can open within it.
        if (level < FoldLevel::signatures && insideFile_.contains(path)) level = FoldLevel::signatures;
        if (level == FoldLevel::line) {
            closed_.insert(path);
            units.push_back({FoldTreeRole::file, path, path, std::nullopt});
            return;
        }
        if (shown.size() >= spec_.project.maxRead) {
            ++held_;
            closed_.insert(path);
            units.push_back({FoldTreeRole::file, path, path, std::nullopt});
            return;
        }
        units.push_back({FoldTreeRole::openFile, std::format("=== {} {} ===", path, revision_), path, shown.size()});
        shown.push_back({std::move(path), level});
    }

    void run(std::string_view folderPath, std::vector<std::string>& pending)
    {
        if (pending.empty()) return;
        if (pending.size() < spec_.project.minRun) {
            for (const auto& name : pending) units.push_back({FoldTreeRole::file, joined(folderPath, name), joined(folderPath, name), std::nullopt});
        } else {
            units.push_back({FoldTreeRole::run, std::format("... {} files: {} .. {} ({})", pending.size(), pending.front(), pending.back(), folderAddress(folderPath)),
                             folderAddress(folderPath), std::nullopt});
        }
        pending.clear();
    }

    FoldLevel folderLevel(const std::string& path, FoldLevel derived, const FolderSetting* parent, std::optional<FoldLevel> subtree) const
    {
        FoldLevel level = derived;
        if (subtree) level = *subtree;
        if (parent && parent->children) level = *parent->children;
        if (const auto at = folders_.find(path); at != folders_.end() && at->second.self) level = *at->second.self;
        if (level < FoldLevel::names && ancestors_.contains(path)) level = FoldLevel::names;
        return level;
    }

    void folder(const Node& node, const std::string& path, FoldLevel level, std::optional<FoldLevel> inherited)
    {
        units.push_back({FoldTreeRole::folder, std::format("{}  {} {}", folderAddress(path), node.filesBelow, node.filesBelow == 1 ? "file" : "files"), folderAddress(path), std::nullopt});
        if (level == FoldLevel::line) return;
        const auto own = folders_.find(path);
        const FolderSetting* setting = own != folders_.end() ? &own->second : nullptr;
        const auto subtree = setting && setting->subtree ? setting->subtree : inherited;

        std::size_t closed = 0, skipped = 0;
        for (const auto& [name, child] : node.dirs) {
            const auto childPath = joined(path, name);
            const auto childLevel = folderLevel(childPath, derivedFolder(level), setting, subtree);
            if (childLevel == FoldLevel::line && !ancestors_.contains(childPath) && ++closed > spec_.project.maxFolders) {
                ++skipped;
                continue;
            }
            folder(child, childPath, childLevel, subtree);
        }
        if (skipped > 0) units.push_back({FoldTreeRole::moreFolders, std::format("... {} more folders ({})", skipped, folderAddress(path)), folderAddress(path), std::nullopt});

        // A folder asked for by name (the root, or one a request names) lists each of its files; runs are for the folders passed through.
        const bool asked = path == folderRoot_ || folderRequests_.contains(path);
        std::vector<std::string> pending;
        for (const auto& name : node.files) {
            const auto childPath = joined(path, name);
            auto childLevel = derivedFile(level);
            if (subtree) childLevel = *subtree;
            if (setting && setting->children) childLevel = *setting->children;
            if (const auto at = fileLevels_.find(childPath); at != fileLevels_.end()) childLevel = at->second;
            if (childLevel == FoldLevel::line && !asked && !named_.contains(childPath)) {
                pending.push_back(name);
                continue;
            }
            run(path, pending);
            showFile(childPath, childLevel);
        }
        run(path, pending);
    }
};

void insert(Node& root, std::string_view path)
{
    Node* at = &root;
    ++at->filesBelow;
    while (true) {
        const auto slash = path.find('/');
        if (slash == std::string_view::npos) {
            at->files.insert(std::string(path));
            return;
        }
        at = &at->dirs[std::string(path.substr(0, slash))];
        ++at->filesBelow;
        path = path.substr(slash + 1);
    }
}

bool wellFormed(std::string_view path)
{
    if (path.empty() || path.front() == '/' || path.back() == '/') return false;
    return path.find("//") == std::string_view::npos;
}

}  // namespace

namespace {
FoldProjectView foldProjectOnce(const DocumentSource& source, const std::string& revision, std::string_view rootPath, const FoldSpec& spec);
}  // namespace

FoldProjectView foldProject(const DocumentSource& source, const std::string& revision, std::string_view rootPath, const FoldSpec& spec)
{
    if (!spec.floor) return foldProjectOnce(source, revision, rootPath, spec);
    const auto root = trimmed(rootPath);
    std::vector<std::string> paths;
    paths = source.list(revision, root.empty() ? Scope{} : Scope{root}).paths;
    const auto cost = [&](const FoldSpec& of) { return foldViewCost(foldProjectOnce(source, revision, rootPath, of).view, of.textOptions); };
    return foldProjectOnce(source, revision, rootPath, detail::raisedToFloor(spec, std::move(paths), cost));
}

namespace {
FoldProjectView foldProjectOnce(const DocumentSource& source, const std::string& revision, std::string_view rootPath, const FoldSpec& spec)
{
    FoldProjectView out;
    const auto root = trimmed(rootPath);
    const auto listing = source.list(revision, root.empty() ? Scope{} : Scope{root});
    const auto notice = [&](std::string text) {
        out.view.rows.push_back({FoldRowKind::notice, std::move(text)});
        out.view.rows.back().role = FoldTreeRole::absent;
        out.rowPath.push_back(folderAddress(root));
    };
    if (!listing.known) {
        notice(std::format("(the tree at {} is not available)", revision));
        return out;
    }

    Node tree;
    for (const auto& path : listing.paths)
        if (wellFormed(path)) {
            insert(tree, path);
            ++out.files;
        }
    // A listing of one path equal to the root is a file root; anything else is the folder (possibly empty) at the root.
    const bool fileRoot = !root.empty() && out.files == 1 && listing.paths.front() == root;
    if (out.files == 0) {
        notice(std::format("({} is not in the tree at {})", root.empty() ? "the project" : root, revision));
        return out;
    }

    Planner plan(spec, revision);
    if (fileRoot) plan.file(root, spec.level);
    else {
        const Node* top = &tree;
        for (std::string_view rest = root; !rest.empty();) {
            const auto slash = rest.find('/');
            top = &top->dirs.find(rest.substr(0, slash))->second;
            rest = slash == std::string_view::npos ? std::string_view{} : rest.substr(slash + 1);
        }
        plan.project(*top, tree, root, spec.level);
    }

    plan.finish();

    std::vector<FileRef> refs;
    for (const auto& item : plan.shown) refs.push_back({revision, item.path});
    out.read = refs.size();
    auto views = refs.empty() ? std::vector<FoldFileView>{} : foldView(source, refs, plan.fileSpec());

    const auto append = [&](FoldFileView& file, const std::string& path) {
        const auto base = out.view.folds.size();
        for (auto& fold : file.view.folds) out.view.folds.push_back(std::move(fold));
        for (auto& row : file.view.rows) {
            if (row.kind == FoldRowKind::fold) row.foldIndex += base;
            out.view.rows.push_back(std::move(row));
            out.rowPath.push_back(path);
        }
    };
    for (auto& unit : plan.units) {
        out.view.rows.push_back({FoldRowKind::tree, std::move(unit.text)});
        out.view.rows.back().role = unit.role;
        out.rowPath.push_back(unit.path);
        if (!unit.shown) continue;
        auto& file = views[*unit.shown];
        if (file.presence != Presence::present) {
            out.view.rows.push_back({FoldRowKind::notice, std::format("(source unavailable for {})", unit.path)});
            out.view.rows.back().role = FoldTreeRole::unavailable;
            out.rowPath.push_back(unit.path);
        } else append(file, unit.path);
    }
    // Rows foldView adds for requests that name no listed file.
    for (std::size_t i = refs.size(); i < views.size(); ++i) append(views[i], views[i].file.path);
    return out;
}
}  // namespace

}  // namespace sub0canvas
