// sub0canvas coverage: the files of a revision that no tree-sitter grammar reads (R-BLK-16).
//
//   sub0canvas coverage [--repo DIR] [--rev REV] [--json] [--] [PATHSPEC...]
#include <sub0canvas/block_index.hpp>

#include "cli_util.hpp"
#include "git_source.hpp"

#include <print>
#include <string>
#include <vector>

namespace sub0canvas::app {

int coverageCommand(int argc, char** argv)
{
    std::string repo = ".", revision = "HEAD";
    std::vector<std::string> pathspecs;
    bool json = false;
    Args args(argc, argv, 2);
    while (const auto arg = args.next()) {
        const std::string& a = arg->text;
        if (arg->operand) pathspecs.push_back(a);
        else if (a == "--repo") repo = orFail(args.value(a));
        else if (a == "--rev") revision = orFail(args.value(a));
        else if (a == "--json") json = true;
        else fail("unknown option " + a);
    }
    orFail(requireValue("--repo", repo));
    orFail(requireRevision("--rev", revision));
    for (const auto& pathspec : pathspecs) orFail(requireValue("a pathspec", pathspec));

    const GitSource source(repo);
    const auto commit = source.resolve(revision);
    if (!commit) fail("unknown revision " + revision);
    const auto listing = source.list(*commit, pathspecs);
    if (!listing.known) fail("could not list the files of " + revision);

    // A file's extension names its language; only a file without one is read, to see what it holds.
    const auto& languages = defaultLanguages();
    std::vector<FileRef> unnamed;
    for (const auto& path : listing.paths) {
        const auto file = path.substr(path.find_last_of('/') + 1);
        if (const auto dot = file.rfind('.'); dot == std::string::npos || dot == 0) unnamed.push_back({*commit, path});
    }
    const auto texts = source.read(unnamed);

    Coverage coverage;
    std::size_t next = 0;
    for (const auto& path : listing.paths) {
        std::string_view text;
        if (next < unnamed.size() && unnamed[next].path == path) {
            if (next < texts.size()) text = texts[next].text;
            ++next;
        }
        const auto language = languages.detect(path, text);
        const auto* provider = languages.provider(language);
        const std::string name = provider ? provider->name() : std::string{};
        countCoverage(coverage, path, {language, name, !provider ? OutlineSupport::none : provider->legacy() ? OutlineSupport::legacy : OutlineSupport::tree});
    }

    if (json) {
        std::println("{{\"files\":{},\"coverage\":{}}}", listing.paths.size(), coverageJson(coverage));
        return 0;
    }
    std::size_t gaps = 0;
    for (const auto& [key, files] : coverage) {
        gaps += files;
        const std::string_view what = !key.language.empty() ? std::string_view{key.language} : !key.extension.empty() ? std::string_view{key.extension} : "(no extension)";
        std::println("{}  {}{}{}  {} {}{}", supportName(key.support), what, key.provider.empty() ? "" : "  ", key.provider, files, files == 1 ? "file" : "files",
                     key.support == OutlineSupport::legacy ? " -- migrate" : "");
    }
    std::println("{} of {} files are read by no tree-sitter grammar", gaps, listing.paths.size());
    return 0;
}

}  // namespace sub0canvas::app
