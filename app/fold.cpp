#include "cli_util.hpp"
#include "filesystem_source.hpp"

#include "sub0canvas/outline.hpp"

namespace sub0canvas::app {

int foldCommand(int argc, char** argv)
{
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
