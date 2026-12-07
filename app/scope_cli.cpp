#include "cli_util.hpp"
#include "envelope.hpp"
#include "file_body_store.hpp"
#include "live_text.hpp"
#include "projection.hpp"
#include "scope_archive.hpp"
#include "scope_dir.hpp"
#include "source_placement.hpp"
#include "source_publication.hpp"
#include "tag_visibility.hpp"
#include "sub0canvas/content_id.hpp"
#include "sub0canvas/query.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <iostream>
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
    std::println("       sub0canvas scope provider ARCHIVE");
    std::println("       sub0canvas scope provider --live ROOT [--snapshot FILE | --source-scope SCOPE] [--feeds DIRECTORY]");
    std::println("       sub0canvas scope publish-source ROOT SCOPE SNAPSHOT");
    std::println("Close a directory-backed scope, archive it outside live roots, or inspect a verified archive.");
    std::println("The events command writes one NDJSON event per line in Canvas merge order.");
}

constexpr std::string_view kEventProviderSchema = "canvas-event-provider-1";
constexpr std::string_view kSourceDocument = "source";

struct DocumentVersion
{
    std::string snapshot, sequence;
};

// Only records owned by the source scope supply layer contents. The full cut still
// supplies visibility, including a private tag written from another scope.
template <class ReadSource>
std::expected<std::string, std::string> scopedLayers(const Store& owned, const Store& authority, const QueryPolicy& policy,
    std::string_view scope, ReadSource read)
{
    std::optional<PublishedAnchorResolver> resolver;
    json::Writer w;
    w.beginObject();
    for (const auto& [name, items] : owned.state().layers) {
        bool started = false;
        int number = 0;
        for (const StoredItem* item : items) {
            ++number;
            if (hiddenStoreItem(owned, policy.hiddenTagPrefixes, item->item.key) ||
                hiddenStoreItem(authority, policy.hiddenTagPrefixes, item->item.key)) continue;
            if (!started) w.key(name).beginArray();
            started = true;
            w.beginObject();
            projection::writeStoredLayerItemMembers(w, owned, *item, number, policy.hiddenTagPrefixes, &authority);
            const auto anchors = owned.sourceAnchors(*item);
            if (!anchors.empty()) {
                if (!resolver) resolver.emplace(read(), scope);
                w.key("sourcePlacements").beginArray();
                for (const auto& anchor : anchors) {
                    if (const auto result = resolver->place(anchor)) w.raw(resolutionJson(*result));
                    else w.null();
                    if (w.view().size() > policy.maxResponseBytes)
                        return std::unexpected("the scoped layer projection exceeds the query response limit");
                }
                w.endArray();
            }
            w.endObject();
            if (w.view().size() > policy.maxResponseBytes)
                return std::unexpected("the scoped layer projection exceeds the query response limit");
        }
        if (started) w.endArray();
    }
    return w.endObject().take();
}

struct ScopedLayerProjection
{
    explicit ScopedLayerProjection(std::vector<Event> events)
        : owned([] { StoreOptions options; options.retainEvents = false; return options; }())
    {
        owned.merge(std::move(events));
    }

    Store owned;
    std::string sequence, version;
    std::expected<std::string, std::string> layers;
};

template <class ReadSource>
void writeLayerCut(json::Writer& w, std::string_view head, ScopedLayerProjection& projection, const Store& authority,
    std::string_view scope, ReadSource read, std::string_view previous = {})
{
    if (head != projection.sequence) {
        bool sourceUnavailable = false;
        projection.layers = scopedLayers(projection.owned, authority, QueryPolicy{}, scope, [&] {
            auto snapshot = read();
            sourceUnavailable = snapshot.empty();
            return snapshot;
        });
        projection.sequence = sourceUnavailable ? std::string{} : std::string(head);
        projection.version = projection.layers ? contentId(std::string(head) + contentId(*projection.layers)) : std::string{};
    }
    if (!projection.layers) {
        w.key("layerCut").null();
        w.kv("layerProblem", projection.layers.error());
        return;
    }
    if (projection.version != previous)
        w.key("layerCut").beginObject().kv("document", kSourceDocument).kv("sequence", head)
            .kv("version", projection.version).kvRaw("layers", *projection.layers).endObject();
}

struct ProviderSource
{
    std::filesystem::path file, feeds, bodies;
    std::string pin, sourceScope;
    SourcePublications publications;
    DocumentVersion current, previous;
    std::string lastInput;
    LiveTextIndex liveText;
    std::optional<ScopedLayerProjection> layers;

    // The development binding reads one producer-owned bundle. Writers publish by atomic
    // replacement so an open input names one complete file even if a writer publishes again.
    std::expected<void, std::string> refresh()
    {
        if (file.empty()) return {};
        std::error_code ec;
        const auto status = std::filesystem::symlink_status(file, ec);
        if (ec == std::errc::no_such_file_or_directory || status.type() == std::filesystem::file_type::not_found) {
            current = previous = {};
            lastInput.clear();
            return {};
        }
        if (ec || !std::filesystem::is_regular_file(status)) return std::unexpected("the live source snapshot is not a regular file");
        auto bytes = readSourceSnapshotBundle(file);
        if (!bytes) return std::unexpected(bytes.error());
        if (*bytes == lastInput && !current.sequence.empty()) return {};
        auto snapshot = sourceSnapshot(*bytes);
        if (!snapshot) return std::unexpected(snapshot.error());
        auto sequence = contentId(*snapshot);
        if (sequence != current.sequence) {
            previous = std::move(current);
            current = {std::move(*snapshot), std::move(sequence)};
        }
        lastInput = std::move(*bytes);
        return {};
    }
};

/// Use the native query for event order, bounds, paging, and visibility. The archive binding carries
/// its frontier as text so a JavaScript receiver can round-trip the 64-bit Lamport values.
std::string providerReply(Store& store, LiveScopeEvents* live, ProviderSource& source, bool& conflicted, std::string_view line)
{
    using envelope::Failure;
    envelope::Common request;
    auto error = [&](const Failure& cause) { return envelope::errorResponse(kEventProviderSchema, request.op, request.idJson, cause); };
    if (line.size() > QueryPolicy{}.maxRequestBytes) return error({"too-large", "", "the provider request exceeds the query limit"});

    try {
        std::optional<Frontier> frontier;
        std::optional<std::int64_t> limit;
        std::string cursor, stateName, selector, pin, documentId, sequence, layerVersion;
        std::optional<std::string> feedKey;
        std::optional<std::pair<std::int64_t, std::int64_t>> offsets;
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
            else if (name == "pin") pin = envelope::stringValue(value, name);
            else if (name == "document") documentId = envelope::stringValue(value, name);
            else if (name == "sequence") sequence = envelope::stringValue(value, name);
            else if (name == "layerVersion") layerVersion = envelope::stringValue(value, name);
            else if (name == "key") feedKey = envelope::stringValue(value, name);
            else if (name == "offsets") {
                simdjson::ondemand::object fields;
                if (value.get_object().get(fields)) throw Failure{"bad-request", "offsets", "expected a channel-offset object"};
                offsets.emplace();
                for (auto field : fields) {
                    const std::string channel(json::keyOf(field));
                    if (channel == "thinking") offsets->first = envelope::wholeValue(field.value(), "offsets.thinking");
                    else if (channel == "answer") offsets->second = envelope::wholeValue(field.value(), "offsets.answer");
                    else throw Failure{"unknown-field", "offsets." + channel, "supported channels are thinking and answer"};
                }
            } else return false;
            return true;
        });
        if (!request.unknown.empty()) return error({"unknown-field", request.unknown.front(), "event provider fields are fixed"});
        const bool manifest = request.op == "manifest";
        const bool state = request.op == "state";
        const bool document = request.op == "document";
        const bool feedRead = request.op == "live";
        const bool transcript = request.op == "transcript";
        const bool textRead = feedRead || transcript;
        const bool changes = request.op == "changes";
        if (!layerVersion.empty() && !changes) return error({"bad-request", "layerVersion", "only changes takes a layer version"});
        if (!manifest && !state && !document && !textRead && !changes)
            return error({"unknown-op", "op", "this provider offers manifest, document, changes, state, live and transcript"});
        if (textRead && (!feedKey || feedKey->empty()))
            return error({"bad-request", "key", "a text read requires a key"});
        if (feedRead && !offsets) return error({"bad-request", "offsets", "live requires offsets"});
        if (!textRead && (feedKey || offsets)) return error({"bad-request", "op", "only text reads take key and offsets"});
        if (textRead && (frontier || limit || !cursor.empty())) return error({"bad-request", "op", "text reads take no event paging fields"});
        if (!manifest && !pin.empty()) return error({"bad-request", "pin", "send an archive pin to manifest"});
        if (manifest && !pin.empty() && pin != source.pin) return error({"gone", "pin", "the pinned archive is unavailable"});
        if (!document && (!documentId.empty() || !sequence.empty())) return error({"bad-request", "op", "only document takes a snapshot version"});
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
                if (!conflicted) {
                    store = std::move(next);
                    if (!source.sourceScope.empty()) {
                        source.publications.rebuild(store.events(), source.sourceScope);
                        source.layers.emplace(live->scopedEvents(source.sourceScope));
                    }
                }
            }
        }
        if (conflicted) return error({"not-available", "", "the source contains conflicting writer records"});
        const QueryDocument projection(nullptr, &store);
        const QueryServer server(projection);
        const bool sourceVisible = source.sourceScope.empty() ||
            !hiddenStoreItem(store, server.policy().hiddenTagPrefixes, sourcePublicationSubject(source.sourceScope));
        DocumentVersion retained;
        const DocumentVersion* version = nullptr;
        if (document) {
            if (const auto ready = source.refresh(); !ready) return error({"not-available", "document", ready.error()});
            if (documentId == kSourceDocument && !sequence.empty() && sourceVisible) {
                if (sequence == source.current.sequence) version = &source.current;
                else if (sequence == source.previous.sequence) version = &source.previous;
                else if (source.publications.versions.contains(sequence)) {
                    auto snapshot = readPublishedSourceSnapshot(source.bodies, sequence);
                    if (!snapshot) return error({"not-available", "sequence", snapshot.error()});
                    retained = {std::move(*snapshot), sequence};
                    version = &retained;
                }
            }
            if (!version) return error({"gone", "sequence", "the exact source document version is unavailable"});
        }
        json::Writer query;
        query.beginObject().kv("op", manifest || document || textRead ? "info" : state ? "activity" : "events");
        if (!request.idJson.empty()) query.kvRaw("id", request.idJson);
        if (state) {
            if (!selector.empty()) query.kvRaw("selector", selector);
            if (limit) query.key("limit").num(*limit);
        } else if (!manifest && !document && !textRead) {
            query.kv("source", "store");
            if (frontier) query.kvRaw("frontier", frontier->toJson());
            if (limit) query.key("limit").num(*limit);
            if (!cursor.empty()) query.kv("cursor", cursor);
        }
        query.endObject();

        const std::string reply = server.handle(query.view());
        json::Writer out;
        out.beginObject().kv("schema", kEventProviderSchema).kv("op", request.op);
        bool completedChanges = false;
        json::withObject(reply, [&](simdjson::ondemand::object& object) {
            for (auto member : object) {
                const std::string_view name = json::keyOf(member);
                if (name == "op" || name == "schema") continue;
                if ((manifest || document || textRead) && name != "at" && name != "ok" && name != "id" && name != "error") continue;
                const std::string_view raw = member.value().raw_json();
                if (name == "frontier") {
                    completedChanges = changes;
                    out.kv(name, raw);
                }
                else out.kvRaw(name, raw);
            }
        });
        if (manifest || (completedChanges && (!source.file.empty() || !source.sourceScope.empty()))) {
            if (const auto ready = source.refresh(); !ready) return error({"not-available", "document", ready.error()});
            out.key("documents").beginArray();
            const auto& head = source.publications.head.empty() ? source.current.sequence : source.publications.head;
            if (sourceVisible && !head.empty()) out.beginObject().kv("id", kSourceDocument).kv("sequence", head).endObject();
            out.endArray();
            if (manifest && sourceVisible && !source.pin.empty()) out.kv("pin", source.pin);
            if (source.layers) {
                if (sourceVisible && !head.empty()) {
                    writeLayerCut(out, head, *source.layers, store, source.sourceScope, [&]() -> std::string {
                        if (head == source.current.sequence) return source.current.snapshot;
                        return readPublishedSourceSnapshot(source.bodies, head).value_or(std::string{});
                    }, layerVersion);
                } else out.key("layerCut").null();
            }
        }
        if (feedRead || (!source.feeds.empty() && (manifest || completedChanges))) {
            source.liveText.refresh(source.feeds);
            const auto feeds = source.liveText.feeds();
            const auto visible = [&](const LiveTextFeed& feed) { return visibleLiveTextFeed(feed, store, server.policy().hiddenTagPrefixes); };
            if (feedRead) {
                const auto found = std::ranges::find(feeds, *feedKey, &LiveTextFeed::key);
                if (found == feeds.end() || !visible(*found)) return error({"not-found", "key", "live text feed unavailable"});
                writeLiveTextPage(out, source.feeds, *found, offsets->first, offsets->second);
            } else {
                out.key("feeds").beginArray();
                for (const auto& feed : feeds) {
                    if (visible(feed)) out.beginObject().kv("kind", "text@1").kv("key", feed.key).kv("label", feed.label).endObject();
                }
                out.endArray();
            }
        }
        if (transcript) writeSavedTranscript(out, source.bodies, store, server.policy().hiddenTagPrefixes, *feedKey, offsets);
        if (version) out.kv("document", kSourceDocument).kv("sequence", version->sequence).kvRaw("entries", version->snapshot);
        return out.endObject().take();
    } catch (const Failure& cause) {
        return error(cause);
    } catch (const simdjson::simdjson_error&) {
        return error({"bad-request", "", "expected a JSON request object"});
    }
}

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
        ScopedLayerProjection layers(std::move(ownedEvents));
        writeLayerCut(out, sequence, layers, store, archive.scope, [&] { return std::string_view{archive.snapshot}; });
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

int serveProvider(Store store, LiveScopeEvents* live = nullptr, ProviderSource source = {})
{
    bool conflicted = store.conflicts() != 0;
    for (std::string request; std::getline(std::cin, request);) {
        std::println("{}", providerReply(store, live, source, conflicted, request));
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
    if (command != "seal" && command != "archive" && command != "verify" && command != "events" && command != "replay" && command != "provider" && command != "publish-source")
        fail("expected scope seal, archive, verify, events, replay, publish-source or provider (see sub0canvas scope --help)");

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
        std::filesystem::path root{operand("ROOT")};
        LiveScopeEvents live(root);
        ProviderSource source;
        source.bodies = root / ".bodies";
        while (const auto option = args.next()) {
            if (!option->operand && option->text == "--source-scope" && source.sourceScope.empty()) {
                source.sourceScope = orFail(args.value(option->text));
                if (!validScopeName(source.sourceScope)) fail("scope provider needs a valid source scope");
                continue;
            }
            std::filesystem::path* path = nullptr;
            if (!option->operand && option->text == "--snapshot" && source.file.empty()) path = &source.file;
            else if (!option->operand && option->text == "--feeds" && source.feeds.empty()) path = &source.feeds;
            if (!path) fail(std::format("unexpected argument to scope provider: {}", option->text));
            *path = orFail(args.value(option->text));
            if (path->empty()) fail(std::format("scope provider {} needs a path", option->text));
        }
        if (!source.file.empty() && !source.sourceScope.empty()) fail("choose --snapshot or --source-scope");
        return serveProvider(Store{}, &live, std::move(source));
    }
    if (command == "verify" || command == "events" || command == "replay" || command == "provider") {
        const std::filesystem::path archive{operand("ARCHIVE")};
        finishArgs();
        if (command == "provider" || command == "replay") {
            auto verified = readScopeArchive(archive);
            if (!verified) fail(verified.error(), kOperationalError);
            if (command == "replay") {
                exportReplay(std::move(*verified), archive / ".bodies");
                return 0;
            }
            auto owned = verified->scopedEvents();
            Store store;
            store.merge(std::move(verified->events));
            ProviderSource document;
            document.bodies = archive / ".bodies";
            document.sourceScope = verified->scope;
            document.publications.rebuild(store.events(), document.sourceScope);
            document.layers.emplace(std::move(owned));
            if (!verified->snapshot.empty()) {
                document.current.snapshot = std::move(verified->snapshot);
                document.current.sequence = contentId(document.current.snapshot);
            }
            if (!document.current.sequence.empty() || !document.publications.head.empty()) {
                json::Writer pin;
                document.pin = pin.beginObject().kv("publication", verified->publication)
                    .kvRaw("frontier", store.frontier().toJson()).endObject().take();
            }
            return serveProvider(std::move(store), nullptr, std::move(document));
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
