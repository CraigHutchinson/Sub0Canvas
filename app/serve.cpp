// The standard-input transport of the server (serve_host.hpp): one request per line, one response per line, until the input ends.
#include "serve_loop.hpp"

#include <charconv>
#include <iostream>
#include <string>

namespace sub0canvas::app {

int serveCommand(int argc, char** argv)
{
    io::ServeOptions options;
    unsigned workers = 0;
    const auto usage = [] {
        std::cerr << "usage: sub0canvas serve [--repo NAME=DIR]... [--as person/<name>|agent/<name> [--doc NAME]] [--archive DIR]\n"
                     "                        [--views DIR [--vouched yes]] [--workers N]\n"
                     "                        [--live ROOT [--source-scope SCOPE] [--feeds DIR]]\n";
        return 2;
    };
    for (int i = 2; i < argc; i += 2) {
        const std::string_view flag = argv[i];
        const std::string value = i + 1 < argc ? argv[i + 1] : "";
        if (value.empty()) return usage();
        const auto once = [&](std::filesystem::path& path) {
            if (!path.empty()) return false;
            path = value;
            return true;
        };
        if (flag == "--repo") {
            const auto at = value.find('=');
            if (at == 0 || at == std::string::npos || at + 1 == value.size()) return usage();
            options.repos.insert_or_assign(value.substr(0, at), value.substr(at + 1));
        } else if (flag == "--as" && options.actor.empty()
                   && ((value.starts_with("person/") && value.size() > 7) || (value.starts_with("agent/") && value.size() > 6))) {
            options.actor = value;
        } else if (flag == "--doc" && options.document.empty()) {
            options.document = value;
        } else if (flag == "--views") {
            if (!once(options.views)) return usage();
        } else if (flag == "--vouched" && value == "yes") {
            options.actorsVouched = true;
        } else if (flag == "--workers" && workers == 0) {
            const auto [end, failed] = std::from_chars(value.data(), value.data() + value.size(), workers);
            if (failed != std::errc{} || end != value.data() + value.size() || workers == 0 || workers > 16) return usage();
        } else if (flag == "--archive") {
            if (!once(options.archive)) return usage();
        } else if (flag == "--live") {
            if (!once(options.live.root)) return usage();
        } else if (flag == "--feeds") {
            if (!once(options.live.feeds)) return usage();
        } else if (flag == "--source-scope" && options.live.sourceScope.empty() && validScopeName(value)) {
            options.live.sourceScope = value;
        } else return usage();
    }
    const auto& live = options.live;
    if (live.root.empty() && (!live.feeds.empty() || !live.sourceScope.empty())) return usage();
    io::ServeHost host(std::move(options));
    io::serveLoop(std::cin, std::cout, host, workers);
    return 0;
}

}  // namespace sub0canvas::app
