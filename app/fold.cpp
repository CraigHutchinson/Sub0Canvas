#include "cli_util.hpp"
#include "filesystem_source.hpp"
#include "fold_tool.hpp"

#include <algorithm>
#include <charconv>
#include <iostream>
#include <limits>

#include "sub0canvas/outline.hpp"

namespace sub0canvas::app {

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
        std::println("sub0canvas fold FILE [LEVEL] [--fold TARGET LEVEL]... [--reveal FIRST-LAST]...");
        std::println("Levels: line, names, context, declarations, full");
        std::println("Targets: FILE, FILE#*, FILE#**, FILE#NAME, FILE#NAME/* or FILE#NAME/**");
        std::println("Workspace: --file FILE (repeatable), --workspace-budget BYTES");
        std::println("Options: --root DIR, --format descriptive|ranges, --line-numbers all|nonWhitespace|folds, --budget BYTES, --short-bodies LINES");
        return 0;
    }
    Args args(argc, argv, 2);
    std::string path;
    std::vector<std::string> additionalFiles;
    std::optional<std::string> root;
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
        else if (arg->text == "--file") additionalFiles.push_back(orFail(args.value(arg->text)));
        else if (arg->text == "--workspace-budget") spec.workspaceBudget = readCount(arg->text, std::numeric_limits<std::size_t>::max());
        else if (arg->text == "--budget") spec.budget = readCount(arg->text, 1024 * 1024);
        else if (arg->text == "--short-bodies") spec.autoExpandBodyLines = readCount(arg->text, 256 * 1024);
        else fail("unknown fold option: " + arg->text + " (see sub0canvas fold --help)");
    }
    if (path.empty()) fail("fold needs a file");

    std::error_code error;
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
        if (request.kind == FoldRequestKind::summary) request = io::foldSetting(*selected, request.target, *request.level);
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
