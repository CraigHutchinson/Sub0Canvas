// A folded project, folder or file (docs/FOLDING.md 11.2 to 11.6): the listing of a root becomes a tree, the tree is walked in the one total order, and only the
// files shown above their name line are read, as one batch through `foldView`.
#include "sub0canvas/outline.hpp"
#include "fold_floor.hpp"
#include "fold_focus.hpp"
#include "fold_plan.hpp"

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

/// A root's listing as the tree it is planned from.
struct Rooted
{
    Node tree;
    std::string root;
    std::size_t files = 0;
    bool fileRoot = false;
    std::map<std::string, std::string> notes;

    Rooted(const Listing& listing, std::string rootPath) : root(std::move(rootPath)), notes(listing.notes)
    {
        std::string onlyFile;
        for (const auto& path : listing.paths)
            if (wellFormed(path)) {
                insert(tree, path);
                if (++files == 1) onlyFile = path;
            }
        // A listing of one path equal to the root is a file root; anything else is the folder (possibly empty) at the root.
        fileRoot = !root.empty() && files == 1 && onlyFile == root;
    }

    void plan(Planner& planner, FoldLevel level) const
    {
        if (fileRoot) {
            planner.file(root, level);
        } else {
            const Node* top = &tree;
            for (std::string_view rest = root; !rest.empty();) {
                const auto slash = rest.find('/');
                const auto it = top->dirs.find(rest.substr(0, slash));
                if (it == top->dirs.end()) {
                    top = nullptr;
                    break;
                }
                top = &it->second;
                rest = slash == std::string_view::npos ? std::string_view{} : rest.substr(slash + 1);
            }
            if (top != nullptr) planner.project(*top, tree, root, level);
        }
        planner.finish();
    }
};

/// The bytes a project view has with some files raised, as `raisedToFloor` asks it: the listing is planned afresh (a raised file leaves its run), and each
/// file's rows are measured once per level.
class FloorCost
{
public:
    FloorCost(const DocumentSource& source, const std::string& revision, const std::string& root, const FoldSpec& spec)
        : source_(source), revision_(revision), rooted_(source.list(revision, root.empty() ? Scope{} : Scope{root}), root), probe_(spec)
    {
        probe_.floor.reset();
        probe_.overlays.clear();   // as `foldView`'s floor: records are not content
        probe_.workspaceBudget.reset();   // a raise is judged as it would render, not after the budget pass has cut it back
    }

    std::size_t operator()(const detail::RaisedLevels& raised)
    {
        if (rooted_.files == 0) return 0;
        const FoldSpec spec = detail::withRaised(probe_, raised);
        Planner plan(spec, revision_);
        rooted_.plan(plan, spec.level);
        std::vector<FileRef> refs;
        for (const auto& item : plan.shown) refs.push_back({revision_, item.path});
        const auto texts = source_.read(refs);   // one batch for the files not seen before
        const FoldSpec files = plan.fileSpec();
        const auto note = [&](const std::string& path) {
            const auto at = rooted_.notes.find(path);
            return at == rooted_.notes.end() ? std::size_t{0} : at->second.size() + 1;
        };
        std::map<std::string_view, std::vector<FoldRequest>, std::less<>> requests;
        for (const auto& request : files.requests) requests[request.path].push_back(request);
        std::size_t bytes = 0;
        for (const auto& unit : plan.units) {
            bytes += unit.text.size() + 1;
            if (unit.role == FoldTreeRole::file || unit.role == FoldTreeRole::openFile) bytes += note(unit.path);
            if (!unit.shown) continue;
            if (texts[*unit.shown].presence != Presence::present) {
                bytes += unavailable(unit.path).size() + 1;
                continue;
            }
            const auto [at, fresh] = known_.try_emplace({unit.path, plan.shown[*unit.shown].level});
            if (fresh) {
                FoldSpec one = files;
                one.requests = requests[unit.path];
                for (const auto& file : foldView(source_, {refs[*unit.shown]}, one)) at->second += foldViewCost(file.view, one.textOptions);
            }
            bytes += at->second;
        }
        // Rows for requests that name no shown file.
        FoldSpec unviewed = files;
        std::erase_if(unviewed.requests, [&](const FoldRequest& request) {
            return std::ranges::any_of(plan.shown, [&](const Shown& item) { return item.path == request.path; });
        });
        if (!unviewed.requests.empty())
            for (const auto& file : foldView(source_, {}, unviewed)) bytes += foldViewCost(file.view, unviewed.textOptions);
        return bytes;
    }

    static std::string unavailable(std::string_view path) { return std::format("(source unavailable for {})", path); }

private:
    const DocumentSource& source_;
    std::string revision_;
    Rooted rooted_;
    FoldSpec probe_;
    std::map<std::pair<std::string, FoldLevel>, std::size_t> known_;
};

}  // namespace

namespace {
FoldProjectView foldProjectOnce(const DocumentSource& source, const std::string& revision, std::string_view rootPath, const FoldSpec& spec, bool chargeListing = true);
std::vector<std::string> closableFolders(const std::vector<std::string>& paths, const std::string& root, const FoldSpec& spec);
FoldSpec withClosed(const FoldSpec& spec, const std::vector<std::string>& folders, std::size_t count);
}  // namespace

FoldRequest foldSetting(const FileRef& file, std::string_view target, FoldLevel level)
{
    FoldRequest setting{file.path, std::string(target), FoldRequestKind::summary, level, file.revision};
    setting.apply = FoldApply::target;
    if (!target.starts_with(file.path) || target.size() <= file.path.size() || target[file.path.size()] != '#')
        return setting;

    const auto outlineTarget = target.substr(file.path.size() + 1);
    if (outlineTarget == "*" || outlineTarget == "**") {
        setting.target = file.path;
        setting.apply = outlineTarget == "*" ? FoldApply::children : FoldApply::subtree;
    } else if (outlineTarget.ends_with("/*") || outlineTarget.ends_with("/**")) {
        const bool recursive = outlineTarget.ends_with("/**");
        setting.target.resize(target.size() - (recursive ? 3 : 2));
        setting.apply = recursive ? FoldApply::subtree : FoldApply::children;
    }
    return setting;
}

FoldRequest foldTreeSetting(const std::string& revision, std::string_view target, FoldLevel level)
{
    // A trailing `/` is a folder whatever its name holds; `#` otherwise starts a target inside a file (`a.cpp#Foo/*`).
    if (const auto split = target.find('#'); !target.ends_with('/') && split != target.npos && split > 0)
        return foldSetting({revision, std::string(target.substr(0, split))}, target, level);
    auto apply = FoldApply::target;
    std::string path(target);
    if (path.ends_with("/**")) {
        apply = FoldApply::subtree;
        path.resize(path.size() - 2);
    } else if (path.ends_with("/*")) {
        apply = FoldApply::children;
        path.resize(path.size() - 1);
    }
    FoldRequest setting{path, path, FoldRequestKind::summary, level, revision};
    setting.apply = apply;
    return setting;
}

FoldProjectView foldProject(const DocumentSource& source, const std::string& revision, std::string_view rootPath, const FoldSpec& spec)
{
    if (!spec.floor && !spec.workspaceBudget) return foldProjectOnce(source, revision, rootPath, spec);
    const detail::ReadOnceSource held(source);
    const auto root = trimmed(rootPath);
    const auto paths = held.list(revision, root.empty() ? Scope{} : Scope{root}).paths;
    FoldSpec wanted = spec;
    if (spec.floor) {
        FloorCost floorCost(held, revision, root, spec);
        std::vector<FileRef> files;
        for (const auto& path : paths) files.push_back({revision, path});
        std::vector<std::string> nearestFirst;
        for (auto& file : detail::byFocus(spec, std::move(files), held)) nearestFirst.push_back(std::move(file.path));
        wanted = detail::raisedToFloor(spec, nearestFirst, std::ref(floorCost));
    }
    auto view = foldProjectOnce(held, revision, rootPath, wanted);
    if (!wanted.workspaceBudget || foldViewCost(view.view, wanted.textOptions) <= *wanted.workspaceBudget) return view;

    // Over the maximum with the files already folded: the listing folds too, the folders furthest from the focus first. Fewest closed that fits.
    const auto folders = closableFolders(paths, root, wanted);
    std::optional<FoldProjectView> fitted;
    std::size_t low = 1, high = folders.size();
    while (low <= high) {
        const std::size_t mid = low + (high - low) / 2;
        auto trial = foldProjectOnce(held, revision, rootPath, withClosed(wanted, folders, mid));
        if (foldViewCost(trial.view, wanted.textOptions) <= *wanted.workspaceBudget) {
            fitted = std::move(trial);
            high = mid - 1;
        } else low = mid + 1;
    }
    // A maximum nothing can meet closes nothing: the listing stays whole and the files share the allowance, rather than lose both and still be over.
    if (fitted) return std::move(*fitted);
    auto whole = foldProjectOnce(held, revision, rootPath, wanted, false);
    // Over, and said so once: a view of names alone has no file text whose reduction would have said it.
    for (std::size_t i = whole.view.rows.size(); i-- > 0;)
        if (whole.view.rows[i].kind == FoldRowKind::notice && whole.view.rows[i].text.starts_with(detail::kBudgetNoticeStart)) {
            whole.view.rows.erase(whole.view.rows.begin() + static_cast<std::ptrdiff_t>(i));
            whole.rowPath.erase(whole.rowPath.begin() + static_cast<std::ptrdiff_t>(i));
        }
    const auto bytes = foldViewCost(whole.view, wanted.textOptions);
    if (bytes > *wanted.workspaceBudget) {
        const auto unit = detail::costUnit(wanted.textOptions);
        whole.over = bytes - *wanted.workspaceBudget;
        whole.view.rows.push_back({FoldRowKind::notice, std::format("{}{} {}; the whole view uses {} {}, {} over)", detail::kBudgetNoticeStart,
                                                                    *wanted.workspaceBudget, unit, bytes, unit, whole.over)});
        whole.rowPath.push_back(folderAddress(root));
    }
    return whole;
}

namespace {
/// The folders under `root` that nothing the reader named is in, furthest from the focus first, then deepest: what may close to its one line.
std::vector<std::string> closableFolders(const std::vector<std::string>& paths, const std::string& root, const FoldSpec& spec)
{
    std::set<std::string> folders;
    for (const auto& path : paths)
        for (auto at = path.rfind('/'); at != std::string::npos && at > 0; at = path.rfind('/', at - 1)) folders.insert(path.substr(0, at));
    const auto keep = [&](std::string_view named) {
        const std::string key = trimmed(named);
        for (auto it = folders.begin(); it != folders.end();)
            it = key == *it || key.starts_with(*it + "/") ? folders.erase(it) : std::next(it);
    };
    for (const auto& request : spec.requests) keep(request.path);
    for (const auto& path : spec.nearest) keep(path);
    if (!root.empty()) keep(root);
    std::vector<std::string> out(folders.begin(), folders.end());
    std::ranges::stable_sort(out, std::greater<>{}, [&](const std::string& folder) {
        return std::pair{detail::folderDistance(spec, folder), static_cast<std::size_t>(std::ranges::count(folder, '/'))};
    });
    return out;
}

/// `spec` with the first `count` of `folders` closed. A folder inside a closed one is left unsaid: naming it would hold its parent open.
FoldSpec withClosed(const FoldSpec& spec, const std::vector<std::string>& folders, std::size_t count)
{
    const std::set<std::string> closed(folders.begin(), folders.begin() + static_cast<std::ptrdiff_t>(count));
    FoldSpec out = spec;
    for (const auto& folder : closed) {
        bool inside = false;
        for (auto at = folder.rfind('/'); !inside && at != std::string::npos && at > 0; at = folder.rfind('/', at - 1)) inside = closed.contains(folder.substr(0, at));
        if (!inside) out.requests.push_back({folder + "/", "", FoldRequestKind::summary, FoldLevel::line});
    }
    return out;
}

FoldProjectView foldProjectOnce(const DocumentSource& source, const std::string& revision, std::string_view rootPath, const FoldSpec& spec, bool chargeListing)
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

    const Rooted rooted(listing, root);
    out.files = rooted.files;
    if (out.files == 0) {
        notice(std::format("({} is not in the tree at {})", root.empty() ? "the project" : root, revision));
        return out;
    }

    Planner plan(spec, revision);
    rooted.plan(plan, spec.level);

    std::vector<FileRef> refs;
    for (const auto& item : plan.shown) refs.push_back({revision, item.path});
    out.read = refs.size();
    // The listing lines around the files are part of what the reader pays for: the files share what they leave of the allowance.
    auto fileSpec = plan.fileSpec();
    if (chargeListing && fileSpec.workspaceBudget) {
        FoldView listed;
        for (const auto& unit : plan.units) {
            listed.rows.push_back({FoldRowKind::tree, unit.text});
            listed.rows.back().role = unit.role;
        }
        for (const auto& [path, note] : listing.notes) listed.rows.push_back({FoldRowKind::notice, note});
        listed.rows.push_back({FoldRowKind::notice, detail::budgetNotice(*fileSpec.workspaceBudget, *fileSpec.workspaceBudget, fileSpec.textOptions)});
        *fileSpec.workspaceBudget -= std::min(foldViewCost(listed, fileSpec.textOptions), *fileSpec.workspaceBudget);
    }
    auto views = refs.empty() ? std::vector<FoldFileView>{} : foldView(source, refs, fileSpec);

    // The allowance line `foldView` gives its first file speaks of the whole view: it goes at the view's end.
    std::optional<FoldRow> allowance;
    if (!views.empty()) {
        auto& rows = views.front().view.rows;
        const auto at = std::ranges::find_if(rows, [](const FoldRow& row) {
            return row.kind == FoldRowKind::notice && row.text.starts_with(detail::kBudgetNoticeStart);
        });
        if (at != rows.end()) {
            allowance = std::move(*at);
            rows.erase(at);
        }
    }
    const auto append = [&](FoldFileView& file, const std::string& path) {
        const auto base = out.view.folds.size();
        for (auto& fold : file.view.folds) out.view.folds.push_back(std::move(fold));
        for (auto& row : file.view.rows) {
            if (row.kind == FoldRowKind::fold) row.foldIndex += base;
            out.view.rows.push_back(std::move(row));
            out.rowPath.push_back(path);
        }
    };
    std::set<std::string, std::less<>> said;
    const auto say = [&](const std::string& note, const std::string& path) {
        out.view.rows.push_back({FoldRowKind::notice, note});
        out.rowPath.push_back(path);
    };
    for (auto& unit : plan.units) {
        out.view.rows.push_back({FoldRowKind::tree, std::move(unit.text)});
        out.view.rows.back().role = unit.role;
        out.rowPath.push_back(unit.path);
        if (unit.role == FoldTreeRole::file || unit.role == FoldTreeRole::openFile)
            if (const auto at = listing.notes.find(unit.path); at != listing.notes.end()) say(at->second, unit.path), said.insert(at->first);
        if (!unit.shown) continue;
        auto& file = views[*unit.shown];
        if (file.presence != Presence::present) {
            out.view.rows.push_back({FoldRowKind::notice, FloorCost::unavailable(unit.path)});
            out.view.rows.back().role = FoldTreeRole::unavailable;
            out.rowPath.push_back(unit.path);
        } else append(file, unit.path);
    }
    // Rows foldView adds for requests that name no listed file.
    for (std::size_t i = refs.size(); i < views.size(); ++i) append(views[i], views[i].file.path);
    // What the source says of a path is always in the view: at its end when the view has no line for the path (a submodule, a file in a closed folder).
    for (const auto& [path, note] : listing.notes)
        if (!said.contains(path) && (root.empty() || path == root || path.starts_with(std::string(root) + "/"))) say(note, folderAddress(root));
    if (allowance) {
        out.view.rows.push_back(std::move(*allowance));
        out.rowPath.push_back(folderAddress(root));
    }
    return out;
}
}  // namespace

}  // namespace sub0canvas
