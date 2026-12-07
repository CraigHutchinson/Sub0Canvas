// The standard-input transport of the server (serve_host.hpp): one request per line, one response per line, until the input ends.
#include "serve_host.hpp"
#include "envelope.hpp"

#include <iostream>
#include <string>

namespace sub0canvas::app {

int serveCommand(int argc, char** argv)
{
    io::ServeOptions options;
    for (int i = 2; i < argc; i += 2) {
        const std::string_view flag = argv[i];
        const std::string value = i + 1 < argc ? argv[i + 1] : "";
        const auto at = value.find('=');
        if (flag != "--repo" || at == 0 || at == std::string::npos || at + 1 == value.size()) {
            std::cerr << "usage: sub0canvas serve [--repo NAME=DIR]...\n";
            return 2;
        }
        options.repos.insert_or_assign(value.substr(0, at), value.substr(at + 1));
    }
    io::ServeHost host(std::move(options));
    for (std::string line; std::getline(std::cin, line);) std::cout << host.handle(line) << '\n' << std::flush;
    return 0;
}

}  // namespace sub0canvas::app
