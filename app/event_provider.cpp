#include "event_provider.hpp"

#include "envelope.hpp"
#include "projection.hpp"
#include "source_placement.hpp"
#include "source_publication.hpp"
#include "tag_visibility.hpp"
#include "sub0canvas/content_id.hpp"
#include "sub0canvas/query.hpp"

#include <algorithm>

namespace sub0canvas::io {
namespace {

using namespace sub0canvas::app;

constexpr std::string_view kSourceDocument = "source";

struct DocumentVersion
{
    std::string snapshot, sequence;
};

// Only records owned by the source scope supply layer contents. The full cut still
// supplies visibility, including a private tag written from another scope.
std::expected<std::string, std::string> scopedLayers(const Store& owned, const Store& authority, const QueryPolicy& policy,
    std::string_view scope, const std::function<std::string()>& read)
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

struct ProviderSource
{
    std::filesystem::path feeds, bodies;
    std::string pin, sourceScope;
    SourcePublications publications;
    DocumentVersion current;   ///< an archive's explicit source snapshot
    LiveTextIndex liveText;
    std::optional<ScopedLayerProjection> layers;
};

/// Use the native query for event order, bounds, paging, and visibility. The archive binding carries
/// its frontier as text so a JavaScript receiver can round-trip the 64-bit Lamport values.
std::string providerReply(Store& store, app::LiveScopeEvents* live, ProviderSource& source, bool& conflicted, std::string_view line)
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
            } else if (name == "source") (void)envelope::stringValue(value, name);   // how a server found this provider
            else if (name == "limit") {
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
            if (documentId == kSourceDocument && !sequence.empty() && sourceVisible) {
                if (sequence == source.current.sequence) version = &source.current;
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
        if (manifest || (completedChanges && !source.sourceScope.empty())) {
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

}  // namespace

ScopedLayerProjection::ScopedLayerProjection(std::vector<Event> events)
    : owned([] { StoreOptions options; options.retainEvents = false; return options; }())
{
    owned.merge(std::move(events));
}

void writeLayerCut(json::Writer& w, std::string_view head, ScopedLayerProjection& projection, const Store& authority,
    std::string_view scope, const std::function<std::string()>& read, std::string_view previous)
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

struct EventProvider::State
{
    Store store;
    std::optional<app::LiveScopeEvents> live;
    ProviderSource source;
    bool conflicted = false;
};

EventProvider::EventProvider(std::unique_ptr<State> state) : state_(std::move(state)) {}
EventProvider::~EventProvider() = default;

std::expected<std::unique_ptr<EventProvider>, std::string> EventProvider::archive(const std::filesystem::path& directory)
{
    auto verified = app::readScopeArchive(directory);
    if (!verified) return std::unexpected(verified.error());
    auto state = std::make_unique<State>();
    auto owned = verified->scopedEvents();
    state->store.merge(std::move(verified->events));
    state->conflicted = state->store.conflicts() != 0;
    ProviderSource& source = state->source;
    source.bodies = directory / ".bodies";
    source.sourceScope = verified->scope;
    source.publications.rebuild(state->store.events(), source.sourceScope);
    source.layers.emplace(std::move(owned));
    if (!verified->snapshot.empty()) {
        source.current.snapshot = std::move(verified->snapshot);
        source.current.sequence = contentId(source.current.snapshot);
    }
    if (!source.current.sequence.empty() || !source.publications.head.empty()) {
        json::Writer pin;
        source.pin = pin.beginObject().kv("publication", verified->publication)
            .kvRaw("frontier", state->store.frontier().toJson()).endObject().take();
    }
    return std::unique_ptr<EventProvider>(new EventProvider(std::move(state)));
}

std::unique_ptr<EventProvider> EventProvider::live(const LiveEventsOptions& options)
{
    auto state = std::make_unique<State>();
    state->live.emplace(options.root);
    state->source.bodies = options.root / ".bodies";
    state->source.feeds = options.feeds;
    state->source.sourceScope = options.sourceScope;
    return std::unique_ptr<EventProvider>(new EventProvider(std::move(state)));
}

std::string EventProvider::handle(std::string_view request)
{
    return providerReply(state_->store, state_->live ? &*state_->live : nullptr, state_->source, state_->conflicted, request);
}

}  // namespace sub0canvas::io
