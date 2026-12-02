#include "cli_util.hpp"
#include "filesystem_source.hpp"

#include "sub0canvas/outline.hpp"

#include <simdjson.h>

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
    const auto file = std::filesystem::absolute(path, error);
    if (error) fail("cannot resolve " + path, kOperationalError);
    const FileSystemSource source(file.parent_path());
    const auto revision = source.resolve(kWorktreeRevision);
    if (!revision) fail("cannot open the worktree for " + path, kOperationalError);
    const auto texts = source.read({{*revision, file.filename().generic_string()}});
    if (texts.front().presence != Presence::present) fail("cannot read " + path, kOperationalError);
    const auto& text = texts.front().text;
    if (text.contains('\0') || !simdjson::validate_utf8(text)) fail("fold needs UTF-8 source text", kOperationalError);

    std::print("{}", renderFoldView(regionFoldView(path, *revision, text, open)));
    return 0;
}

}  // namespace sub0canvas::app
