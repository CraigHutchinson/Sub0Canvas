#include "cli_util.hpp"
#include "browse_session.hpp"
#include "filesystem_source.hpp"
#include "fold_tool.hpp"
#include "git_source.hpp"
#include "worktree_tip.hpp"

#include <algorithm>
#include <charconv>
#include <iostream>
#include <limits>

#include "sub0canvas/outline.hpp"

namespace sub0canvas::app {
namespace {

std::filesystem::path pathFrom(const std::string& name) { return std::filesystem::path(std::u8string(name.begin(), name.end())); }

std::string portablePath(const std::filesystem::path& path)
{
    const auto text = path.generic_u8string();
    return std::string(text.begin(), text.end());
}

/// A folder, the project or (at a commit) a file of a repository as one folded view: the text the viewer draws, from the same call. Addresses are the
/// repository's own, as the output prints them. The tree is `rev`'s, else the working tree's, else (outside git) the directory's.
int foldTree(const std::string& operand, const std::optional<std::string>& base, const std::optional<std::string>& rev, FoldSpec spec)
{
    std::error_code error;
    const auto from = pathFrom(base.value_or("."));
    auto at = std::filesystem::weakly_canonical(from / pathFrom(operand), error);
    if (error) fail("cannot resolve " + operand, kOperationalError);
    // A folder a commit holds need not be on disk: git is asked from the nearest folder that is.
    auto probe = at;
    while (!std::filesystem::is_directory(probe, error) && probe.has_relative_path()) probe = probe.parent_path();
    // Asked only where there is a `.git` above, so a plain directory gets no git complaint.
    // When `--root` is given without `--rev`, stop searching at `--root` so an ignored subfolder (e.g. `out/`) is folded as a plain directory.
    const auto bound = (base && !rev) ? std::filesystem::weakly_canonical(from, error) : std::filesystem::path{};
    bool repository = false;
    for (auto up = probe; !repository; up = up.parent_path()) {
        repository = std::filesystem::exists(up / ".git", error);
        if (repository || up == up.parent_path()) break;
        if (!bound.empty() && up == bound) break;
    }
    const auto tip = repository ? WorktreeTip::open(portablePath(probe)) : nullptr;

    std::unique_ptr<GitSource> commit;
    std::unique_ptr<FileSystemSource> directory;
    std::string revision = kWorktreeRevision, root;
    const auto under = [&](const std::filesystem::path& top) {
        const auto relative = portablePath(at.lexically_relative(std::filesystem::weakly_canonical(top, error)));
        if (relative == ".." || relative.starts_with("../")) fail(operand + " is outside the repository", kOperationalError);
        return relative == "." ? std::string{} : relative;
    };
    if (rev) {
        const auto top = tip ? tip->root() : portablePath(from);
        commit = std::make_unique<GitSource>(top);
        const auto resolved = commit->resolve(*rev);
        if (!resolved) fail("cannot resolve revision " + *rev, kOperationalError);
        revision = *resolved;
        root = under(pathFrom(top));   // without a working tree (a bare repository) the operand is a path from its top
    } else if (tip) {
        if (!tip->refresh()) fail("cannot read the working tree", kOperationalError);
        root = under(pathFrom(tip->root()));
    } else {
        // Outside git the tree is `--root`, else this directory when it holds the operand, else the operand itself.
        auto top = from;
        const auto here = portablePath(at.lexically_relative(std::filesystem::weakly_canonical(from, error)));
        if (!base && (here == ".." || here.starts_with("../"))) top = at;
        directory = std::make_unique<FileSystemSource>(top);
        root = under(top);
    }
    while (root.ends_with('/')) root.pop_back();
    for (auto& request : spec.requests) {
        if (request.kind == FoldRequestKind::summary) request = foldTreeSetting(revision, request.target, *request.level);
        else if (const auto split = request.target.find('#'); split != std::string::npos) {
            request.path = request.target.substr(0, split);
            // A range is addressed within its file; a name keeps the whole `PATH#NAME` address, as its output prints it.
            if (request.kind == FoldRequestKind::revealRange || request.target.find_first_not_of("0123456789-", split + 1) == std::string::npos)
                request.target.erase(0, split + 1);
            request.revisionSeen = revision;
        } else fail("--open in a folder takes PATH#NAME or PATH#FIRST-LAST, and --reveal PATH#FIRST-LAST");
    }
    if (spec.budget) spec.workspaceBudget = std::exchange(spec.budget, std::nullopt);
    constexpr auto kMax = io::BrowseSession::kMaxFileBytes;
    const auto shown = commit ? io::ShownSource(*commit, kMax) : tip ? io::ShownSource(*tip, kMax) : io::ShownSource(*directory, kMax);
    const auto result = foldProject(shown, revision, root, spec);
    if (result.files == 0)
        fail("nothing to fold at " + operand + (tip && !commit ? ": git lists no file there (an ignored folder or a submodule? --root DIR folds a directory as it is)" : ""),
             kOperationalError);
    std::print("{}", renderFoldView(result.view, spec.textOptions));
    return 0;
}

}  // namespace

int foldCommand(int argc, char** argv)
{
    if (argc == 3 && std::string_view(argv[2]) == "--request") {
        std::string request(io::kMaxFoldToolRequestBytes + 1, '\0');
        std::cin.read(request.data(), static_cast<std::streamsize>(request.size()));
        request.resize(static_cast<std::size_t>(std::cin.gcount()));
        const auto result = io::foldToolJson(request);
        if (!result) fail(result.error());
        std::print("{}\n", *result);
        return 0;
    }
    if (argc == 3 && std::string_view(argv[2]) == "--help") {
        std::println("sub0canvas fold FILE [LEVEL] [--fold TARGET LEVEL]... [--open TARGET]... [--reveal FIRST-LAST]...");
        std::println("sub0canvas fold DIR [LEVEL] [--fold ADDRESS LEVEL]... [--open PATH#NAME]... [--reveal PATH#FIRST-LAST]... [--rev REVISION]");
        std::println("Levels: line, names, context, declarations, full");
        std::println("Addresses in a folder, as its output prints them: DIR/, DIR/*, DIR/**, PATH, PATH#NAME");
        std::println("Targets: FILE, FILE#*, FILE#**, FILE#NAME, FILE#NAME/* or FILE#NAME/**");
        std::println("Workspace: --file FILE (repeatable), --workspace-budget BYTES");
        std::println("Options: --root DIR, --format descriptive|ranges, --line-numbers all|nonWhitespace|folds, --budget BYTES, --short-bodies LINES");
        std::println("Band: --floor BYTES raises files nearest the focus first, up to the budget; --nearest PATH (repeatable) ranks a file, nearest first");
        return 0;
    }
    Args args(argc, argv, 2);
    std::string path;
    std::vector<std::string> additionalFiles;
    std::optional<std::string> root, rev;
    std::optional<FoldLevel> initial;
    FoldSpec spec;
    FoldTextOptions textOptions;
    const auto readLevel = [](const std::string& name) {
        const auto level = io::parseFoldLevel(name);
        if (!level) fail("unknown fold level: " + name);
        return *level;
    };
    const auto readCount = [&](const std::string& option, std::size_t limit) {
        const auto value = orFail(args.value(option));
        std::size_t count = 0;
        const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), count);
        if (error != std::errc{} || end != value.data() + value.size() || count > limit)
            fail("invalid value for " + option);
        return count;
    };
    while (const auto arg = args.next()) {
        if (arg->operand) {
            if (path.empty()) path = arg->text;
            else if (!initial) initial = readLevel(arg->text);
            else fail("fold expects one file and one optional level");
        } else if (arg->text == "--fold") {
            auto target = orFail(args.value(arg->text));
            spec.requests.push_back({{}, std::move(target), FoldRequestKind::summary, readLevel(orFail(args.value(arg->text)))});
        } else if (arg->text == "--open" || arg->text == "--reveal") {
            const auto kind = arg->text == "--open" ? FoldRequestKind::expand : FoldRequestKind::revealRange;
            spec.requests.push_back({{}, orFail(args.value(arg->text)), kind, {}});
        } else if (arg->text == "--format") {
            const auto format = io::parseFoldTextFormat(orFail(args.value(arg->text)));
            if (!format) fail("expected --format descriptive or ranges");
            textOptions.format = *format;
        } else if (arg->text == "--line-numbers") {
            const auto numbering = io::parseFoldLineNumbers(orFail(args.value(arg->text)));
            if (!numbering) fail("expected --line-numbers all, nonWhitespace or folds");
            textOptions.lineNumbers = *numbering;
        } else if (arg->text == "--root") root = orFail(args.value(arg->text));
        else if (arg->text == "--rev") rev = orFail(args.value(arg->text));
        else if (arg->text == "--file") additionalFiles.push_back(orFail(args.value(arg->text)));
        else if (arg->text == "--workspace-budget") spec.workspaceBudget = readCount(arg->text, std::numeric_limits<std::size_t>::max());
        else if (arg->text == "--budget") spec.budget = readCount(arg->text, 1024 * 1024);
        else if (arg->text == "--floor") spec.floor = readCount(arg->text, 1024 * 1024);
        else if (arg->text == "--nearest") spec.nearest.push_back(orFail(args.value(arg->text)));
        else if (arg->text == "--short-bodies") spec.autoExpandBodyLines = readCount(arg->text, 256 * 1024);
        else fail("unknown fold option: " + arg->text + " (see sub0canvas fold --help)");
    }
    if (path.empty()) fail("fold needs a file or a folder");

    std::error_code error;
    if (rev || std::filesystem::is_directory(pathFrom(root.value_or(".")) / pathFrom(path), error)) {
        if (!additionalFiles.empty()) fail("--file lists files; a folder or a revision is a tree");
        spec.level = initial.value_or(FoldLevel::names);
        spec.textOptions = textOptions;
        return foldTree(path, root, rev, std::move(spec));
    }
    const auto file = std::filesystem::absolute(std::filesystem::path(std::u8string(path.begin(), path.end())), error);
    if (error) fail("cannot resolve " + path, kOperationalError);
    const bool workspace = !additionalFiles.empty();
    const auto rootPath = root ? std::filesystem::path(std::u8string(root->begin(), root->end())) :
        workspace ? std::filesystem::path(".") : file.parent_path();
    const FileSystemSource source(rootPath);
    const auto revision = source.resolve(kWorktreeRevision);
    if (!revision) fail("cannot open the worktree for " + path, kOperationalError);
    const auto sourcePath = [](const std::string& name) {
        const auto portable = std::filesystem::path(std::u8string(name.begin(), name.end())).generic_u8string();
        return std::string(portable.begin(), portable.end());
    };
    const auto filename = file.filename().generic_u8string();
    std::vector<FileRef> refs{{*revision, root || workspace ? sourcePath(path) : std::string(filename.begin(), filename.end())}};
    for (const auto& name : additionalFiles) {
        const auto portable = sourcePath(name);
        if (portable.empty() || std::ranges::any_of(refs, [&](const auto& ref) { return ref.path == portable; }))
            fail("expected distinct, nonempty --file arguments");
        refs.push_back({*revision, portable});
    }
    spec.level = initial.value_or(FoldLevel::signatures);
    spec.textOptions = textOptions;
    for (auto& request : spec.requests) {
        const FileRef* selected = &refs.front();
        if (request.target == path || request.target.starts_with(path + "#"))
            request.target.replace(0, path.size(), selected->path);
        std::size_t matched = 0;
        for (const auto& ref : refs) {
            if (ref.path.size() > matched && (request.target == ref.path || request.target.starts_with(ref.path + "#"))) {
                matched = ref.path.size();
                selected = &ref;
            }
        }
        if (request.kind == FoldRequestKind::summary) request = foldSetting(*selected, request.target, *request.level);
        else {
            request.path = selected->path;
            request.revisionSeen = selected->revision;
        }
    }
    const auto views = foldView(source, refs, spec);
    for (const auto& view : views)
        if (view.presence != Presence::present) fail("cannot read " + (workspace ? view.file.path : path), kOperationalError);
    for (const auto& view : views) {
        if (workspace) std::println("=== {} ===", view.file.path);
        std::print("{}", renderFoldView(view.view, textOptions));
    }
    return 0;
}

}  // namespace sub0canvas::app
