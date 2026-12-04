#include "cli_util.hpp"
#include "file_body_store.hpp"
#include "scope_archive.hpp"
#include "scope_dir.hpp"

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

namespace sub0canvas::app {

namespace {

void printHelp()
{
    std::println("usage: sub0canvas scope seal ROOT SCOPE");
    std::println("       sub0canvas scope archive ROOT SCOPE DESTINATION [--body ID]...");
    std::println("       sub0canvas scope verify ARCHIVE");
    std::println("       sub0canvas scope events ARCHIVE");
    std::println("Close a directory-backed scope, archive it outside live roots, or inspect a verified archive.");
    std::println("The events command writes one NDJSON event per line in Canvas merge order.");
}

}  // namespace

int scopeCommand(int argc, char** argv)
{
    const std::string command = argc < 3 ? "" : argv[2];
    if (command == "--help" || command == "-h") {
        printHelp();
        return 0;
    }
    if (command != "seal" && command != "archive" && command != "verify" && command != "events")
        fail("expected scope seal, archive, verify or events (see sub0canvas scope --help)");

    Args args(argc, argv, 3);
    auto operand = [&](std::string_view name) {
        auto arg = args.next();
        if (!arg || !arg->operand || arg->text.empty()) fail(std::format("scope {} needs {}", command, name));
        return std::move(arg->text);
    };
    auto finishArgs = [&] {
        if (const auto arg = args.next()) fail(std::format("unexpected argument to scope {}: {}", command, arg->text));
    };
    if (command == "verify" || command == "events") {
        const std::filesystem::path archive{operand("ARCHIVE")};
        finishArgs();
        auto events = readArchive(archive);
        if (!events) fail(events.error(), kOperationalError);
        if (command == "verify") {
            std::println("verified {} events", events->size());
        } else {
            std::ranges::stable_sort(*events, [](const Event& a, const Event& b) { return eventOrder(a, b) < 0; });
            for (const auto& event : *events) std::println("{}", eventJson(event));
        }
        return 0;
    }

    const std::filesystem::path root{operand("ROOT")};
    const std::string scope = operand("SCOPE");
    if (!validScopeName(scope)) fail(std::format("'{}' is not a scope name", scope));
    if (command == "seal") {
        finishArgs();
        const auto sealed = sealScope(root, scope);
        if (!sealed) fail(sealed.error(), kOperationalError);
        std::println("sealed {} segments for {}", *sealed, scope);
        return 0;
    }

    const std::filesystem::path destination{operand("DESTINATION")};
    std::vector<std::string> bodies;
    while (const auto arg = args.next()) {
        if (arg->operand || arg->text != "--body") fail(std::format("unexpected argument to scope archive: {}", arg->text));
        bodies.push_back(orFail(args.value(arg->text)));
    }
    const FileBodyStore source(root / ".bodies");
    const auto archived = archiveScope(root, scope, destination, bodies, source);
    if (!archived) fail(archived.error(), kOperationalError);
    std::println("archived {} to {}", scope, destination.string());
    return 0;
}

}  // namespace sub0canvas::app
