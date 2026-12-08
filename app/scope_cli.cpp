#include "cli_util.hpp"
#include "event_provider.hpp"
#include "file_body_store.hpp"
#include "live_text.hpp"
#include "scope_archive.hpp"
#include "scope_dir.hpp"
#include "source_publication.hpp"
#include "json_util.hpp"
#include "sub0canvas/visibility.hpp"
#include "sub0canvas/content_id.hpp"
#include "sub0canvas/query.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace sub0canvas::app {

namespace {

void printHelp()
{
    std::println("usage: sub0canvas scope seal ROOT SCOPE");
    std::println("       sub0canvas scope archive ROOT SCOPE DESTINATION [--body ID]... [--snapshot FILE]");
    std::println("       sub0canvas scope verify ARCHIVE");
    std::println("       sub0canvas scope events ARCHIVE");
    std::println("       sub0canvas scope replay ARCHIVE > canvas-replay.json");
    std::println("       sub0canvas scope publish-source ROOT SCOPE SNAPSHOT");
    std::println("Close a directory-backed scope, archive it outside live roots, or inspect a verified archive.");
    std::println("The events command writes one NDJSON event per line in Canvas merge order.");
}

constexpr std::string_view kSourceDocument = "source";

void exportReplay(VerifiedScopeArchive archive, const std::filesystem::path& bodies)
{
    constexpr std::size_t maxReplayBytes = 64 * 1024 * 1024;
    Store store;
    auto ownedEvents = archive.scopedEvents();
    store.merge(std::move(archive.events));
    if (store.conflicts()) fail("the archive contains conflicting writer records", kOperationalError);
    const QueryPolicy policy;
    SourcePublications publications;
    const bool visible = !hiddenStoreItem(store, policy.hiddenTagPrefixes, sourcePublicationSubject(archive.scope));
    if (visible) publications.rebuild(store.events(), archive.scope);
    const auto read = [&](const std::string& id) {
        auto snapshot = readPublishedSourceSnapshot(bodies, id);
        if (!snapshot) fail(snapshot.error(), kOperationalError);
        return std::move(*snapshot);
    };
    if (!visible) archive.snapshot.clear();
    else if (!publications.head.empty()) archive.snapshot = read(publications.head);
    json::Writer out;
    out.beginObject().kv("schema", "canvas-replay-1").kv("publication", archive.publication)
        .kvRaw("entries", archive.snapshot.empty() ? "[]" : std::string_view(archive.snapshot));
    std::vector<std::string_view> historicalSequences;
    if (publications.versions.size() > 1) {
        out.key("history").beginArray();
        for (const auto& id : publications.versions) {
            if (id == publications.head) continue;
            historicalSequences.push_back(id);
            out.raw(read(id));
            if (out.view().size() >= maxReplayBytes) fail("the replay export exceeds 64 MiB", kOperationalError);
        }
        out.endArray();
    }
    if (!archive.snapshot.empty()) {
        const std::string sequence = contentId(archive.snapshot);
        out.key("sourceVersions").beginArray();
        out.beginObject().kv("id", kSourceDocument).kv("version", sequence).endObject();
        for (const auto sequence : historicalSequences)
            out.beginObject().kv("id", kSourceDocument).kv("version", sequence).endObject();
        out.endArray();
        io::ScopedLayerProjection layers(std::move(ownedEvents));
        io::writeLayerCut(out, sequence, layers, store, archive.scope, [&] { return archive.snapshot; });
    }
    out.key("touches").beginArray();
    for (const auto& event : store.events()) {
        if (event.kind != kActivityTouch) continue;
        const auto touch = readActivityTouch(event);
        if (!touch || !visibleActivity(store, policy.hiddenTagPrefixes, event, *touch)) continue;
        const std::string encoded = eventJson(event);
        out.beginObject().kv("id", contentId(encoded)).kvRaw("event", encoded).endObject();
        if (out.view().size() >= maxReplayBytes) fail("the replay export exceeds 64 MiB", kOperationalError);
    }
    out.endArray();
    const auto transcripts = writeReplayTranscripts(out, bodies, store, policy.hiddenTagPrefixes, maxReplayBytes);
    if (!transcripts) fail(transcripts.error(), kOperationalError);
    out.endObject();
    if (out.view().size() >= maxReplayBytes) fail("the replay export exceeds 64 MiB", kOperationalError);
    std::println("{}", out.view());
}

}  // namespace

int scopeCommand(int argc, char** argv)
{
    const std::string command = argc < 3 ? "" : argv[2];
    if (command == "--help" || command == "-h") {
        printHelp();
        return 0;
    }
    if (command != "seal" && command != "archive" && command != "verify" && command != "events" && command != "replay" && command != "publish-source")
        fail("expected scope seal, archive, verify, events, replay or publish-source (see sub0canvas scope --help)");

    Args args(argc, argv, 3);
    auto operand = [&](std::string_view name) {
        auto arg = args.next();
        if (!arg || !arg->operand || arg->text.empty()) fail(std::format("scope {} needs {}", command, name));
        return std::move(arg->text);
    };
    auto finishArgs = [&] {
        if (const auto arg = args.next()) fail(std::format("unexpected argument to scope {}: {}", command, arg->text));
    };
    if (command == "verify" || command == "events" || command == "replay") {
        const std::filesystem::path archive{operand("ARCHIVE")};
        finishArgs();
        if (command == "replay") {
            auto verified = readScopeArchive(archive);
            if (!verified) fail(verified.error(), kOperationalError);
            exportReplay(std::move(*verified), archive / ".bodies");
            return 0;
        }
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
    if (command == "publish-source") {
        const std::filesystem::path snapshot{operand("SNAPSHOT")};
        finishArgs();
        const auto sequence = publishSourceSnapshot(root, scope, snapshot);
        if (!sequence) fail(sequence.error(), kOperationalError);
        std::println("{}", *sequence);
        return 0;
    }
    if (command == "seal") {
        finishArgs();
        const auto sealed = sealScope(root, scope);
        if (!sealed) fail(sealed.error(), kOperationalError);
        std::println("sealed {} segments for {}", *sealed, scope);
        return 0;
    }

    const std::filesystem::path destination{operand("DESTINATION")};
    std::vector<std::string> bodies;
    std::string snapshot;
    while (const auto arg = args.next()) {
        if (!arg->operand && arg->text == "--body") bodies.push_back(orFail(args.value(arg->text)));
        else if (!arg->operand && arg->text == "--snapshot" && snapshot.empty()) {
            const auto file = orFail(args.value(arg->text));
            std::ifstream input(file, std::ios::binary);
            if (!input) fail("cannot open the source snapshot", kOperationalError);
            snapshot.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
            if (snapshot.empty()) fail("the source snapshot is empty", kOperationalError);
        } else fail(std::format("unexpected argument to scope archive: {}", arg->text));
    }
    const FileBodyStore source(root / ".bodies");
    const auto archived = archiveScope(root, scope, destination, bodies, source, snapshot);
    if (!archived) fail(archived.error(), kOperationalError);
    std::println("archived {} to {}", scope, destination.string());
    return 0;
}

}  // namespace sub0canvas::app
