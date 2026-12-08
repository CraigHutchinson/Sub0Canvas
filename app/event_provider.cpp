#include "event_provider.hpp"

#include "envelope.hpp"
#include "event_pin.hpp"
#include "projection.hpp"
#include "source_placement.hpp"
#include "source_publication.hpp"
#include "tag_visibility.hpp"
#include "sub0canvas/content_id.hpp"
#include "sub0canvas/query.hpp"

#include <algorithm>
#include <cstdint>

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
    std::string sourceScope;
    DocumentVersion current;   ///< an archive's explicit source snapshot
    LiveTextIndex liveText;
    std::vector<Event> owned;   ///< an archive's events of its own scope
};

/// The source at one cut: all that has been read, or what a pin names.
struct Position
{
    Store store;
    SourcePublications publications;
    std::optional<ScopedLayerProjection> layers;
    std::optional<std::string> pin;   ///< the pin of this cut, once asked for; empty when it has none

    [[nodiscard]] const std::string& head(const ProviderSource& source) const
    {
        return publications.head.empty() ? source.current.sequence : publications.head;
    }
};

std::string snapshotAt(const ProviderSource& source, const std::string& sequence)
{
    if (sequence == source.current.sequence) return source.current.snapshot;
    return readPublishedSourceSnapshot(source.bodies, sequence).value_or(std::string{});
}

void projectLayers(std::string_view head, ScopedLayerProjection& projection, const Store& authority, std::string_view scope,
                   const std::function<std::string()>& read)
{
    if (head == projection.sequence) return;
    bool sourceUnavailable = false;
    projection.layers = scopedLayers(projection.owned, authority, QueryPolicy{}, scope, [&] {
        auto snapshot = read();
        sourceUnavailable = snapshot.empty();
        return snapshot;
    });
    projection.sequence = sourceUnavailable ? std::string{} : std::string(head);
    projection.version = projection.layers ? contentId(std::string(head) + contentId(*projection.layers)) : std::string{};
}

/// The pin of the cut `at`, with what `authority` (all that is known now) hides: empty when the cut has no source to show.
std::string pinOf(Position& at, const ProviderSource& source, const Store& authority)
{
    if (at.pin) return *at.pin;
    const std::string& head = at.head(source);
    const auto hidden = QueryPolicy{}.hiddenTagPrefixes;
    at.pin.emplace();
    if (source.sourceScope.empty() || !at.layers || head.empty() ||
        hiddenStoreItem(authority, hidden, sourcePublicationSubject(source.sourceScope))) return *at.pin;
    projectLayers(head, *at.layers, authority, source.sourceScope, [&] { return snapshotAt(source, head); });
    if (at.layers->sequence != head) return *at.pin;
    std::string shown = head + '\n' + (at.layers->layers ? at.layers->version : at.layers->layers.error()) + '\n';
    for (const Event& event : at.store.events()) {
        shown += eventJson(event);
        shown += visibleStoreEvent(authority, event, hidden) ? "\n" : "-\n";
    }
    at.pin = encodePin({source.sourceScope, head, contentId(shown), at.store.frontier()});
    return *at.pin;
}

std::vector<Event> covered(std::span<const Event> events, const Frontier& frontier)
{
    std::vector<Event> out;
    std::ranges::copy_if(events, std::back_inserter(out), [&](const Event& event) { return frontier.covers(event); });
    return out;
}

/// The cut `text` names, of what is retained: `gone` when its events or its source are not, `not-available` when it would no longer show what it did.
std::expected<std::unique_ptr<Position>, envelope::Failure> reopen(std::string_view text, const Position& tip, const ProviderSource& source,
                                                                   const std::vector<Event>& owned)
{
    const auto fail = [](std::string code, std::string message) { return std::unexpected(envelope::Failure{std::move(code), "pin", std::move(message)}); };
    const auto pin = decodePin(text);
    if (!pin || source.sourceScope.empty() || pin->scope != source.sourceScope) return fail("gone", "this source has no such pin");
    auto events = covered(tip.store.events(), pin->frontier);
    for (const auto& [writer, lamport] : pin->frontier.writers()) {
        if (std::ranges::none_of(events, [&](const Event& e) { return e.writer == writer && e.lamport == lamport; }))
            return fail("gone", "records of the pinned cut are no longer retained");
    }
    auto at = std::make_unique<Position>();
    at->store.merge(std::move(events));
    at->publications.rebuild(at->store.events(), source.sourceScope);
    at->layers.emplace(covered(owned, pin->frontier));
    if (at->head(source) != pin->sequence || snapshotAt(source, pin->sequence).empty())
        return fail("gone", "the pinned source version is no longer retained");
    if (pinOf(*at, source, tip.store) != text) return fail("not-available", "the pinned cut can no longer be shown as it was");
    return at;
}

/// Use the native query for event order, bounds, paging, and visibility. The archive binding carries
/// its frontier as text so a JavaScript receiver can round-trip the 64-bit Lamport values.
std::string providerReply(std::unique_ptr<Position>& tip, std::pair<std::string, std::unique_ptr<Position>>& held, app::LiveScopeEvents* live,
                          ProviderSource& source, bool& conflicted, std::string_view line)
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
        if (feedRead && !pin.empty()) return error({"bad-request", "pin", "a growing text is not part of a pinned cut"});
        if (!document && (!documentId.empty() || !sequence.empty())) return error({"bad-request", "op", "only document takes a snapshot version"});
        if (manifest && (frontier || limit || !cursor.empty())) return error({"bad-request", "op", "manifest takes no paging fields"});
        if (state && stateName != "activity") return error({"not-found", "name", "this provider offers activity state"});
        if (!state && (!stateName.empty() || !selector.empty())) return error({"bad-request", "op", "only state takes name or selector"});
        if (state && (frontier || !cursor.empty())) return error({"bad-request", "op", "state takes a selector and limit"});

        if (live) {
            auto cut = live->refresh();
            if (!cut) return error({"not-available", "", cut.error()});
            if (*cut) {
                auto next = std::make_unique<Position>();
                next->store.merge(std::move(**cut));
                conflicted = next->store.conflicts() != 0;
                if (!conflicted) {
                    if (!source.sourceScope.empty()) {
                        next->publications.rebuild(next->store.events(), source.sourceScope);
                        next->layers.emplace(live->scopedEvents(source.sourceScope));
                    }
                    tip = std::move(next);
                    held = {};   // what is hidden or retained may have changed
                }
            }
        }
        if (conflicted) return error({"not-available", "", "the source contains conflicting writer records"});
        if (!pin.empty() && held.first != pin) {
            auto reopened = reopen(pin, *tip, source, live ? live->scopedEvents(source.sourceScope) : source.owned);
            if (!reopened) return error(reopened.error());
            held = {pin, std::move(*reopened)};
        }
        Position& at = pin.empty() ? *tip : *held.second;
        const Store& authority = tip->store;
        Store& store = at.store;
        const QueryDocument projection(nullptr, &store);
        const QueryServer server(projection);
        const bool sourceVisible = source.sourceScope.empty() ||
            !hiddenStoreItem(authority, server.policy().hiddenTagPrefixes, sourcePublicationSubject(source.sourceScope));
        DocumentVersion retained;
        const DocumentVersion* version = nullptr;
        if (document) {
            if (documentId == kSourceDocument && !sequence.empty() && sourceVisible) {
                if (sequence == source.current.sequence) version = &source.current;
                else if (at.publications.versions.contains(sequence)) {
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
            const std::string& head = at.head(source);
            if (sourceVisible && !head.empty()) out.beginObject().kv("id", kSourceDocument).kv("sequence", head).endObject();
            out.endArray();
            if (const std::string offered = pin.empty() ? pinOf(at, source, authority) : pin; sourceVisible && !offered.empty())
                out.kv("pin", offered);
            if (at.layers) {
                if (sourceVisible && !head.empty()) {
                    writeLayerCut(out, head, *at.layers, authority, source.sourceScope, [&] { return snapshotAt(source, head); }, layerVersion);
                } else out.key("layerCut").null();
            }
        }
        if (feedRead || (pin.empty() && !source.feeds.empty() && (manifest || completedChanges))) {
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
    projectLayers(head, projection, authority, scope, read);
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
    std::unique_ptr<Position> tip = std::make_unique<Position>();
    std::pair<std::string, std::unique_ptr<Position>> held;   ///< the pinned cut last read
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
    ProviderSource& source = state->source;
    Position& tip = *state->tip;
    source.owned = verified->scopedEvents();
    tip.store.merge(std::move(verified->events));
    state->conflicted = tip.store.conflicts() != 0;
    source.bodies = directory / ".bodies";
    source.sourceScope = verified->scope;
    tip.publications.rebuild(tip.store.events(), source.sourceScope);
    tip.layers.emplace(source.owned);
    if (!verified->snapshot.empty()) {
        source.current.snapshot = std::move(verified->snapshot);
        source.current.sequence = contentId(source.current.snapshot);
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
    return providerReply(state_->tip, state_->held, state_->live ? &*state_->live : nullptr, state_->source, state_->conflicted, request);
}

}  // namespace sub0canvas::io
