#include "cli_util.hpp"
#include "filesystem_source.hpp"
#include "fold_tool.hpp"

#include <iostream>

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
    Args args(argc, argv, 2);
    std::string path;
    std::vector<std::string> open;
    while (const auto arg = args.next()) {
        if (arg->operand && path.empty()) path = arg->text;
        else if (arg->text == "--open" && !arg->operand) open.push_back(orFail(args.value("--open")));
        else fail("fold expects one file and optional --open names");
    }
    if (path.empty()) fail("fold needs a file");

    std::error_code error;
    const auto file = std::filesystem::absolute(std::filesystem::path(std::u8string(path.begin(), path.end())), error);
    if (error) fail("cannot resolve " + path, kOperationalError);
    const FileSystemSource source(file.parent_path());
    const auto revision = source.resolve(kWorktreeRevision);
    if (!revision) fail("cannot open the worktree for " + path, kOperationalError);
    const auto filename = file.filename().generic_u8string();
    const std::string sourcePath(filename.begin(), filename.end());
    FoldSpec spec;
    spec.level = FoldLevel::signatures;
    for (auto& target : open)
        spec.requests.push_back({sourcePath, std::move(target), FoldRequestKind::expand, {}, *revision});
    const auto views = foldView(source, {{*revision, sourcePath}}, spec);
    if (views.front().presence != Presence::present) fail("cannot read " + path, kOperationalError);
    std::print("{}", renderFoldView(views.front().view));
    return 0;
}

}  // namespace sub0canvas::app
