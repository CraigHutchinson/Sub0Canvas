// The standard-input transport of the pinned Git `query-1` source (docs/QUERY.md section 10): one request per line, one response per line.
#include "browse_query.hpp"
#include "envelope.hpp"

#include <iostream>

namespace sub0canvas::app {

int browseCommand(int argc, char** argv)
{
    if (argc != 5) return 2;
    const std::string_view mode = argv[4];
    if (mode != "cli" && mode != "libgit2") return 2;
    auto session = io::BrowseSession::open(argv[2], argv[3], mode == "libgit2" ? GitAccess::libgit2 : GitAccess::cli);
    if (!session) {
        std::cout << envelope::errorResponse(kQuerySchema, "info", {}, {"not-available", "", "repository, revision or selected Git backend unavailable"})
                  << '\n' << std::flush;
        return 2;
    }
    io::BrowseQuery query(std::move(*session), std::string(mode));
    std::cout << query.hello() << '\n' << std::flush;
    for (std::string line; std::getline(std::cin, line);) std::cout << query.handle(line) << '\n' << std::flush;
    return 0;
}

}  // namespace sub0canvas::app
