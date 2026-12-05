#include "cli_util.hpp"
#include "envelope.hpp"
#include "file_body_store.hpp"
#include "scope_archive.hpp"
#include "scope_dir.hpp"
#include "sub0canvas/query.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <iostream>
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
    std::println("       sub0canvas scope provider ARCHIVE");
    std::println("       sub0canvas scope provider --live ROOT  (viewer requests as NDJSON on stdin)");
    std::println("Close a directory-backed scope, archive it outside live roots, or inspect a verified archive.");
    std::println("The events command writes one NDJSON event per line in Canvas merge order.");
}

constexpr std::string_view kEventProviderSchema = "canvas-event-provider-1";

/// Use the native query for event order, bounds, paging, and visibility. The archive binding carries
/// its frontier as text so a JavaScript receiver can round-trip the 64-bit Lamport values.
std::string providerReply(Store& store, LiveScopeEvents* live, bool& conflicted, std::string_view line)
{
    using envelope::Failure;
    envelope::Common request;
    auto error = [&](const Failure& cause) { return envelope::errorResponse(kEventProviderSchema, request.op, request.idJson, cause); };
    if (line.size() > QueryPolicy{}.maxRequestBytes) return error({"too-large", "", "the provider request exceeds the query limit"});

    try {
        std::optional<Frontier> frontier;
        std::optional<std::int64_t> limit;
        std::string cursor, stateName, selector;
        envelope::parse(line, kEventProviderSchema, request, [&](const std::string& name, simdjson::ondemand::value value) {
            if (name == "cursor") {
                if (!value.is_null()) cursor = envelope::stringValue(value, name);
            } else if (name == "frontier") {
                auto result = Frontier::fromJson(envelope::stringValue(value, name));
                if (!result) throw Failure{"bad-request", name, result.error()};
                frontier = std::move(*result);
            } else if (name == "limit") {
                limit = envelope::wholeValue(value, name);
            } else if (name == "name") stateName = envelope::stringValue(value, name);
            else if (name == "selector") selector = value.raw_json().value();
            else return false;
            return true;
        });
        if (!request.unknown.empty()) return error({"unknown-field", request.unknown.front(), "event provider fields are fixed"});
        const bool manifest = request.op == "manifest";
        const bool state = request.op == "state";
        if (!manifest && !state && request.op != "changes")
            return error({"unknown-op", "op", "this provider offers manifest, changes and state"});
        if (manifest && (frontier || limit || !cursor.empty())) return error({"bad-request", "op", "manifest takes no paging fields"});
        if (state && stateName != "activity") return error({"not-found", "name", "this provider offers activity state"});
        if (!state && (!stateName.empty() || !selector.empty())) return error({"bad-request", "op", "only state takes name or selector"});
        if (state && (frontier || !cursor.empty())) return error({"bad-request", "op", "state takes a selector and limit"});

        if (live) {
            auto cut = live->refresh();
            if (!cut) return error({"not-available", "", cut.error()});
            if (*cut) {
                Store next;
                next.merge(std::move(**cut));
                conflicted = next.conflicts() != 0;
                if (!conflicted) store = std::move(next);
            }
        }
        if (conflicted) return error({"not-available", "", "the source contains conflicting writer records"});
        const QueryDocument document(nullptr, &store);
        const QueryServer server(document);
        json::Writer query;
        query.beginObject().kv("op", manifest ? "info" : state ? "activity" : "events");
        if (!request.idJson.empty()) query.kvRaw("id", request.idJson);
        if (state) {
            if (!selector.empty()) query.kvRaw("selector", selector);
            if (limit) query.key("limit").num(*limit);
        } else if (!manifest) {
            query.kv("source", "store");
            if (frontier) query.kvRaw("frontier", frontier->toJson());
            if (limit) query.key("limit").num(*limit);
            if (!cursor.empty()) query.kv("cursor", cursor);
        }
        query.endObject();

        const std::string reply = server.handle(query.view());
        json::Writer out;
        out.beginObject().kv("schema", kEventProviderSchema).kv("op", request.op);
        json::withObject(reply, [&](simdjson::ondemand::object& object) {
            for (auto member : object) {
                const std::string_view name = json::keyOf(member);
                if (name == "op" || name == "schema") continue;
                if (manifest && name != "at" && name != "ok" && name != "id" && name != "error") continue;
                const std::string_view raw = member.value().raw_json();
                if (name == "frontier") out.kv(name, raw);
                else out.kvRaw(name, raw);
            }
        });
        if (manifest) out.kvRaw("documents", "[]");
        return out.endObject().take();
    } catch (const Failure& cause) {
        return error(cause);
    } catch (const simdjson::simdjson_error&) {
        return error({"bad-request", "", "expected a JSON request object"});
    }
}

int serveProvider(Store store, LiveScopeEvents* live = nullptr)
{
    bool conflicted = store.conflicts() != 0;
    for (std::string request; std::getline(std::cin, request);) {
        std::println("{}", providerReply(store, live, conflicted, request));
        if (std::fflush(stdout) != 0) return kOperationalError;
    }
    return 0;
}

}  // namespace

int scopeCommand(int argc, char** argv)
{
    const std::string command = argc < 3 ? "" : argv[2];
    if (command == "--help" || command == "-h") {
        printHelp();
        return 0;
    }
    if (command != "seal" && command != "archive" && command != "verify" && command != "events" && command != "provider")
        fail("expected scope seal, archive, verify, events or provider (see sub0canvas scope --help)");

    Args args(argc, argv, 3);
    auto operand = [&](std::string_view name) {
        auto arg = args.next();
        if (!arg || !arg->operand || arg->text.empty()) fail(std::format("scope {} needs {}", command, name));
        return std::move(arg->text);
    };
    auto finishArgs = [&] {
        if (const auto arg = args.next()) fail(std::format("unexpected argument to scope {}: {}", command, arg->text));
    };
    if (command == "provider" && argc >= 4 && std::string_view(argv[3]) == "--live") {
        const auto flag = args.next();
        (void)flag;
        LiveScopeEvents live(operand("ROOT"));
        finishArgs();
        return serveProvider(Store{}, &live);
    }
    if (command == "verify" || command == "events" || command == "provider") {
        const std::filesystem::path archive{operand("ARCHIVE")};
        finishArgs();
        auto events = readArchive(archive);
        if (!events) fail(events.error(), kOperationalError);
        if (command == "provider") {
            Store store;
            store.merge(std::move(*events));
            return serveProvider(std::move(store));
        }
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
