// review-1 (review_commands.hpp, docs/AGENT_REVIEW.md): validate the whole request, then make the events.
#include "sub0canvas/review_commands.hpp"

#include "anchor_json.hpp"
#include "envelope.hpp"
#include "sub0canvas/content_id.hpp"

#include <algorithm>
#include <cstdint>
#include <format>
#include <optional>
#include <set>
#include <vector>

namespace sub0canvas {

namespace {

using envelope::Failure;

constexpr std::string_view kOps = "inbox, list, subscribe, unsubscribe, comment, reply, state, acknowledge";
constexpr std::size_t kMaxTitleBytes = 200, kKeyHex = 12;

std::int64_t num(std::size_t v) { return static_cast<std::int64_t>(v); }

struct Request : envelope::Common
{
    std::optional<std::string> sub, owner, query, from, title, body, anchor, key, format, to, state, reason, frontier, cursor;
    std::optional<std::int64_t> limit;
    std::optional<bool> detail;
};

/// Each operation's members: a member another operation owns is as unknown to this one as a misspelt name.
std::string_view membersOf(std::string_view op)
{
    if (op == "subscribe") return " sub owner query from ";
    if (op == "unsubscribe") return " sub ";
    if (op == "comment") return " title body anchor key format ";
    if (op == "reply") return " to body title key ";
    if (op == "state") return " key state reason ";
    if (op == "acknowledge") return " sub frontier ";
    if (op == "inbox") return " sub limit cursor detail ";
    if (op == "list") return " limit cursor detail ";
    return {};
}

Request parseRequest(std::string_view text, std::vector<std::string>& named)
{
    Request r;
    envelope::parse(text, kReviewSchema, r, [&](const std::string& key, simdjson::ondemand::value v) {
        auto str = [&](std::optional<std::string>& into) { into = envelope::stringValue(v, key); };
        auto object = [&](std::optional<std::string>& into) {
            simdjson::ondemand::json_type t{};
            if (v.type().get(t) != simdjson::SUCCESS || t != simdjson::ondemand::json_type::object) throw Failure{"bad-request", key, "must be a JSON object"};
            into = std::string{std::string_view{v.raw_json()}};
        };
        if (key == "sub") str(r.sub);
        else if (key == "owner") str(r.owner);
        else if (key == "from") str(r.from);
        else if (key == "title") str(r.title);
        else if (key == "body") str(r.body);
        else if (key == "key") str(r.key);
        else if (key == "format") str(r.format);
        else if (key == "to") str(r.to);
        else if (key == "state") str(r.state);
        else if (key == "reason") str(r.reason);
        else if (key == "cursor") str(r.cursor);
        else if (key == "query") object(r.query);
        else if (key == "anchor") object(r.anchor);
        else if (key == "frontier") object(r.frontier);
        else if (key == "limit") r.limit = envelope::wholeValue(v, key);
        else if (key == "detail") r.detail = envelope::boolValue(v, key);
        else if (key == "session" || key == "view") { (void)envelope::stringValue(v, key); return true; }   // how a server found this log
        else return false;
        named.push_back(key);
        return true;
    });
    return r;
}

const std::string& need(const std::optional<std::string>& member, const char* name, std::string_view what)
{
    if (!member || member->empty()) throw Failure{"bad-request", name, std::format("required: {}", what)};
    return *member;
}

/// Whether a JSON object (already parsed once) has a member of this name.
bool hasMember(const std::string& object, std::string_view name)
{
    bool found = false;
    json::withObject(object, [&](simdjson::ondemand::object& obj) {
        for (auto f : obj) found = found || json::keyOf(f) == name;
    });
    return found;
}

std::string firstLine(std::string_view body)
{
    std::string_view line = body.substr(0, body.find('\n'));
    if (line.size() > kMaxTitleBytes) {
        std::size_t cut = kMaxTitleBytes;
        while (cut > 0 && (static_cast<unsigned char>(line[cut]) & 0xC0) == 0x80) --cut;   // not inside a UTF-8 character
        line = line.substr(0, cut);
    }
    return std::string{line};
}

/// A key unique per writer and reproducible from the log: the writer and the lamport value of the event that will put the item.
std::string newKey(const Store& store, const WriterId& writer)
{
    std::string seed = writer.ns;
    seed += '\0';
    seed += writer.writer;
    seed += '\0';
    seed += std::to_string(store.head() + 1);
    return "rv-" + contentId(seed).substr(0, kKeyHex);
}

std::string anchorOf(const StoredItem& it)
{
    std::string out;
    if (it.data.empty()) return out;
    try {
        json::withObject(it.data, [&](simdjson::ondemand::object& obj) {
            for (auto f : obj) if (json::keyOf(f) == "anchor") out = std::string{std::string_view{f.value().raw_json()}};
        });
    } catch (const simdjson::simdjson_error&) {
    }
    return out;
}

std::string parentOf(const StoredItem& it)
{
    for (const Link& l : it.links) if (l.kind == kRepliesTo) return l.key;
    return {};
}

/// Where an item's anchor is now, when the host can say.
std::optional<Resolution> placementOf(const StoredItem& it, const AnchorPlacer& placer)
{
    if (!placer) return {};
    const std::string anchor = anchorOf(it);
    if (anchor.empty()) return {};
    const auto source = parseSourceAnchor(anchor);
    return source ? placer(*source) : std::nullopt;
}

/// Where an item points, for a person: `path:line`, or empty. `now` wins over the line the anchor was made at, unless the text is gone.
std::string placeOf(const StoredItem& it, const std::optional<Resolution>& now)
{
    if (now && now->outcome != Outcome::orphaned) return std::format("{}:{}", now->path, now->line);
    if (it.item.anchors.empty() || it.item.anchors.front().path.empty()) return {};
    const Anchor& a = it.item.anchors.front();
    return a.line > 0 ? std::format("{}:{}", a.path, a.line) : a.path;
}

std::string summaryLine(const StoredItem& it, const AnchorPlacer& placer)
{
    std::string line = std::format("{} {} {} by {}", it.item.key, stateName(it.state), it.item.kind, it.created.writer.writer);
    const auto now = placementOf(it, placer);
    if (const std::string place = placeOf(it, now); !place.empty()) line += " at " + place;
    if (now && now->outcome == Outcome::orphaned) line += " (text gone)";
    return line + ": " + it.item.title;
}

void writeItem(json::Writer& w, const Store& store, const StoredItem& it, bool detail, const AnchorPlacer& placer)
{
    w.beginObject().kv("key", it.item.key).kv("kind", it.item.kind).kv("state", stateName(it.state)).kv("author", it.created.writer.writer).kv("title", it.item.title);
    if (detail) w.kv("body", it.item.detail);
    const auto now = placementOf(it, placer);
    if (const std::string place = placeOf(it, now); !place.empty()) w.kv("at", place);
    if (detail) {
        if (const std::string anchor = anchorOf(it); !anchor.empty()) w.kvRaw("anchor", anchor);
        if (now) w.kvRaw("placement", resolutionJson(*now));
    }
    if (const std::string parent = parentOf(it); !parent.empty()) w.kv("repliesTo", parent);
    if (it.lastTransition && !it.lastTransition->reason.empty())
        w.kv("stateReason", it.lastTransition->reason).kv("stateBy", it.lastTransition->actor);
    w.key("replies").beginArray();
    for (const Backlink& b : store.linksTo(it.item.key)) {
        if (b.kind != kRepliesTo) continue;
        const StoredItem* reply = store.item(b.fromKey);
        if (reply == nullptr) continue;
        w.beginObject().kv("key", b.fromKey).kv("author", reply->created.writer.writer);
        if (detail) w.kv("body", reply->item.detail);
        w.endObject();
    }
    w.endArray().endObject();
}

struct Ctx
{
    Store& store;
    InboxReader& reader;
    const std::string& actor;
    const ReviewPolicy& policy;
    const Request& req;
    const AnchorPlacer& placer;
    json::Writer w;
};

/// Opens the response. Called after every event is made, so `at` is the position the answer describes.
void begin(Ctx& c)
{
    envelope::open(c.w, kReviewSchema, c.req);
    c.w.key("at").beginObject().kv("storeHead", static_cast<std::int64_t>(c.store.head())).kv("storeEvents", static_cast<std::int64_t>(c.store.eventCount())).endObject();
}

void finish(Ctx& c) { envelope::close(c.w, c.req, false); }

/// The subscription `id`, which this actor owns.
const Subscription& ownSubscription(const Ctx& c, const std::string& id)
{
    const Subscription* s = findSubscription(c.store, id);
    if (s == nullptr) throw Failure{"not-found", "sub", std::format("no subscription {}: subscribe first", id)};
    if (s->owner != c.actor) throw Failure{"forbidden", "sub", std::format("subscription {} belongs to {}, not {}", id, s->owner, c.actor)};
    return *s;
}

/// One page of items with its summary and `next`; true when it is the last page.
bool writePage(Ctx& c, const std::vector<const StoredItem*>& items)
{
    const std::string cut = std::to_string(c.store.eventCount());
    const std::size_t start = c.req.cursor && !c.req.cursor->empty() ? envelope::pageOffset(*c.req.cursor, cut) : 0;
    const std::size_t limit = envelope::pageLimit(c.w, c.req.limit, c.policy.defaultItems, c.policy.maxItems);
    c.w.key("summary").beginArray();
    for (std::size_t i = 0; i < items.size() && i < c.policy.maxSummaryLines; ++i) c.w.str(summaryLine(*items[i], c.placer));
    c.w.endArray();
    c.w.key("items").beginArray();
    std::size_t end = std::min(start, items.size());
    for (std::size_t sent = 0; end < items.size() && sent < limit; ++end, ++sent) writeItem(c.w, c.store, *items[end], c.req.detail.value_or(true), c.placer);
    c.w.endArray();
    const bool last = end >= items.size();
    envelope::next(c.w, last ? std::nullopt : std::optional<std::string>{envelope::pageToken(end, cut)});
    return last;
}

void opInbox(Ctx& c)
{
    const std::string& id = need(c.req.sub, "sub", "the subscription's id");
    (void)ownSubscription(c, id);
    const auto in = c.reader.inbox(id);
    if (!in) throw Failure{"not-found", "sub", in.error()};
    // What this actor did itself is not news to it: an item is listed when another writer's event touched it.
    std::set<std::string_view> others;
    std::size_t own = 0;
    for (const Event& e : in->events) {
        if (e.writer.writer == c.actor) ++own;
        else others.insert(e.subject);
    }
    std::vector<const StoredItem*> items;
    for (const LayerItem& listed : in->items)
        if (others.contains(listed.key))
            if (const StoredItem* it = c.store.item(listed.key)) items.push_back(it);
    begin(c);
    c.w.kv("sub", id);
    c.w.key("counts").beginObject().kv("items", num(items.size())).kv("events", num(in->events.size() - own)).kv("ownEvents", num(own)).endObject();
    // The frontier covers everything the log held, so it comes only with the last page: acknowledging after one page of several would hide the rest.
    if (writePage(c, items)) c.w.kvRaw("frontier", in->frontier.toJson());
    finish(c);
}

void opList(Ctx& c)
{
    std::vector<const StoredItem*> items;
    Query q;
    q.layers = {std::string{kReviewLayer}};
    for (const StoredItem* it : c.store.items(q)) items.push_back(it);
    begin(c);
    c.w.key("counts").beginObject().kv("items", num(items.size())).endObject();
    (void)writePage(c, items);
    finish(c);
}

void opSubscribe(Ctx& c)
{
    const std::string& id = need(c.req.sub, "sub", "an id for the subscription, for example your own name");
    const std::string owner = c.req.owner.value_or(c.actor);
    if (owner != c.actor) throw Failure{"forbidden", "owner", std::format("{} can subscribe only itself", c.actor)};
    const std::string from = c.req.from.value_or("start");
    if (from != "start" && from != "now") throw Failure{"bad-request", "from", "must be start or now"};
    SubscriptionQuery query;
    if (c.req.query) {
        auto parsed = parseSubscriptionQuery(*c.req.query);
        if (!parsed) throw Failure{"bad-request", "query", parsed.error()};
        query = std::move(*parsed);
        // A request that does not name the hidden prefixes keeps the default: a private item is delivered only when asked for.
        if (!hasMember(*c.req.query, "hiddenTagPrefixes")) query.hiddenTagPrefixes = Query{}.hiddenTagPrefixes;
    } else {
        query.layers = {std::string{kReviewLayer}};
    }
    const Subscription* held = findSubscription(c.store, id);
    if (held != nullptr && held->owner != c.actor) throw Failure{"forbidden", "sub", std::format("subscription {} belongs to {}", id, held->owner)};
    const bool changed = held == nullptr || subscriptionQueryJson(held->query) != subscriptionQueryJson(query);
    if (changed) {
        const Frontier start = held == nullptr && from == "now" ? c.store.frontier() : Frontier{};
        if (auto made = subscribe(c.store, id, c.actor, query, start); !made) throw Failure{"not-available", "", made.error()};
    }
    begin(c);
    c.w.kv("sub", id).kv("owner", c.actor).kvBool("changed", changed).kvRaw("query", subscriptionQueryJson(findSubscription(c.store, id)->query));
    finish(c);
}

void opUnsubscribe(Ctx& c)
{
    const std::string& id = need(c.req.sub, "sub", "the subscription's id");
    const bool existed = findSubscription(c.store, id) != nullptr;
    if (existed) {
        (void)ownSubscription(c, id);
        (void)unsubscribe(c.store, id);
    }
    begin(c);
    c.w.kv("sub", id).kvBool("existed", existed);
    finish(c);
}

std::string bodyOf(const Ctx& c)
{
    const std::string& body = need(c.req.body, "body", "the text");
    if (body.size() > c.policy.maxBodyBytes)
        throw Failure{"too-large", "body", std::format("{} bytes; at most {}", body.size(), c.policy.maxBodyBytes)};
    return body;
}

/// A key the request gives may name only an item this actor already put with the same kind: that is a retry or an edit, never a takeover.
void checkOwnKey(const Ctx& c, const std::string& key, std::string_view kind)
{
    if (const StoredItem* it = c.store.item(key))
        if (it->item.kind != kind || it->created.writer.writer != c.actor)
            throw Failure{"bad-request", "key", std::format("{} is already a {} by {}: leave key out to make a new item", key, it->item.kind, it->created.writer.writer)};
}

std::string_view outcomeName(PutOutcome o) { return o == PutOutcome::created ? "created" : o == PutOutcome::updated ? "updated" : "unchanged"; }

ItemInput authored(const Ctx& c, std::string key, std::string_view kind, std::string title, std::string body, const std::string& anchorJson,
                   const std::vector<Anchor>& anchors)
{
    ItemInput in;
    in.item.key = std::move(key);
    in.item.kind = std::string{kind};
    in.item.title = std::move(title);
    in.item.detail = std::move(body);
    in.item.anchors = anchors;
    json::Writer data;
    data.beginObject().kv("author", c.actor);
    if (!anchorJson.empty()) data.kvRaw("anchor", anchorJson);
    data.endObject();
    in.data = data.take();
    return in;
}

void opComment(Ctx& c, const WriterId& writer)
{
    const std::string body = bodyOf(c);
    const std::string format = c.req.format.value_or("text");
    if (format != "text" && format != "markdown") throw Failure{"bad-request", "format", "must be text or markdown"};
    std::string anchorJson;
    std::vector<Anchor> anchors;
    if (c.req.anchor) {
        const auto source = parseSourceAnchor(*c.req.anchor);
        if (!source) throw Failure{"bad-request", "anchor", source.error()};
        anchorJson = sourceAnchorJson(*source);
        Anchor a;
        a.blockId = source->blockId;
        a.path = source->path;
        a.line = source->line;
        anchors.push_back(std::move(a));
    }
    const std::string key = c.req.key ? *c.req.key : newKey(c.store, writer);
    checkOwnKey(c, key, kCommentKind);
    ItemInput in = authored(c, key, kCommentKind, c.req.title ? *c.req.title : firstLine(body), body, anchorJson, anchors);
    if (format == "markdown") in.detailFormat = format;
    const auto put = c.store.putItem(std::string{kReviewLayer}, c.actor, in);
    if (!put) throw Failure{"bad-request", "key", put.error()};
    begin(c);
    c.w.kv("key", key).kv("outcome", outcomeName(*put));
    finish(c);
}

void opReply(Ctx& c, const WriterId& writer)
{
    const std::string& to = need(c.req.to, "to", "the key of the item you reply to");
    const std::string body = bodyOf(c);
    const StoredItem* parent = c.store.item(to);
    if (parent == nullptr) throw Failure{"not-found", "to", std::format("no item {}: use a key from inbox or list", to)};
    const std::string key = c.req.key ? *c.req.key : newKey(c.store, writer);
    if (key == to) throw Failure{"bad-request", "key", "an item cannot reply to itself"};
    checkOwnKey(c, key, kReplyKind);
    if (const StoredItem* held = c.store.item(key); held != nullptr && !parentOf(*held).empty() && parentOf(*held) != to)
        throw Failure{"bad-request", "key", std::format("{} already replies to {}", key, parentOf(*held))};
    // A reply sits where its parent sits, so a subscription on a path or a block takes both.
    const std::string anchorJson = anchorOf(*parent);
    const std::vector<Anchor> anchors = parent->item.anchors;
    const std::string title = c.req.title ? *c.req.title : firstLine("Re: " + parent->item.title);
    const auto put = c.store.putItem(std::string{kReviewLayer}, c.actor, authored(c, key, kReplyKind, title, body, anchorJson, anchors));
    if (!put) throw Failure{"bad-request", "key", put.error()};
    const auto linked = c.store.link(key, std::string{kRepliesTo}, to, c.actor);
    if (!linked) throw Failure{"bad-request", "to", linked.error()};
    begin(c);
    c.w.kv("key", key).kv("repliesTo", to).kv("outcome", outcomeName(*put));
    finish(c);
}

void opState(Ctx& c)
{
    const std::string& key = need(c.req.key, "key", "the item's key");
    const std::string& name = need(c.req.state, "state", "one of open, held, done, verified, dropped");
    const auto state = parseState(name);
    if (!state) throw Failure{"bad-request", "state", "must be one of open, held, done, verified, dropped"};
    if ((*state == ItemState::done || *state == ItemState::dropped) && (!c.req.reason || c.req.reason->empty()))
        throw Failure{"bad-request", "reason", std::format("required to set {}: say what was done, or why not", name)};
    if (c.store.item(key) == nullptr) throw Failure{"not-found", "key", std::format("no item {}: use a key from inbox or list", key)};
    const auto changed = c.store.setState(key, *state, c.actor, c.req.reason.value_or(""));
    if (!changed) throw Failure{"bad-request", "state", changed.error()};
    begin(c);
    c.w.kv("key", key).kv("state", name).kvBool("changed", *changed);
    finish(c);
}

void opAcknowledge(Ctx& c)
{
    const std::string& id = need(c.req.sub, "sub", "the subscription's id");
    const std::string& text = need(c.req.frontier, "frontier", "the frontier object an inbox answer gave");
    (void)ownSubscription(c, id);
    const auto frontier = Frontier::fromJson(text);
    if (!frontier) throw Failure{"bad-request", "frontier", frontier.error()};
    const auto moved = acknowledge(c.store, id, *frontier);
    if (!moved) throw Failure{"bad-request", "frontier", moved.error()};
    begin(c);
    c.w.kv("sub", id).kvBool("moved", *moved);
    finish(c);
}

}  // namespace

bool reviewMayWrite(std::string_view request)
{
    try {
        std::vector<std::string> named;
        const Request r = parseRequest(request, named);
        return r.op == "subscribe" || r.op == "unsubscribe" || r.op == "comment" || r.op == "reply" || r.op == "state" || r.op == "acknowledge";
    } catch (const Failure&) {
        return false;
    } catch (const simdjson::simdjson_error&) {
        return false;
    }
}

std::string ReviewCommands::handle(std::string_view requestText)
{
    auto refuse = [](const std::string& op, const std::string& id, const Failure& f) { return envelope::errorResponse(kReviewSchema, op, id, f); };
    if (requestText.size() > policy_.maxRequestBytes)
        return refuse({}, {}, {"too-large", "", std::format("the request is {} bytes; at most {}", requestText.size(), policy_.maxRequestBytes)});
    Request req;
    std::vector<std::string> named;
    try {
        req = parseRequest(requestText, named);
    } catch (const Failure& f) {
        return refuse({}, {}, f);
    } catch (const simdjson::simdjson_error& e) {
        return refuse({}, {}, {"bad-request", "", std::string{"not a JSON object: "} + simdjson::error_message(e.error())});
    }
    if (req.op.empty()) return refuse({}, req.idJson, {"bad-request", "op", std::format("required; one of {}", kOps)});
    const std::string_view members = membersOf(req.op);
    if (members.empty()) return refuse(req.op, req.idJson, {"unknown-op", "op", std::format("one of {}", kOps)});
    for (const std::string& name : named)
        if (members.find(std::format(" {} ", name)) == std::string_view::npos) req.unknown.push_back(name);
    if (!req.unknown.empty())
        return refuse(req.op, req.idJson, {"unknown-field", req.unknown.front(), std::format("{} takes:{}", req.op, members)});

    Ctx c{store_, reader_, actor_, policy_, req, placer_, {}};
    try {
        if (req.op == "inbox") opInbox(c);
        else if (req.op == "list") opList(c);
        else if (req.op == "subscribe") opSubscribe(c);
        else if (req.op == "unsubscribe") opUnsubscribe(c);
        else if (req.op == "comment") opComment(c, store_.writer());
        else if (req.op == "reply") opReply(c, store_.writer());
        else if (req.op == "state") opState(c);
        else opAcknowledge(c);
    } catch (const Failure& f) {
        return refuse(req.op, req.idJson, f);
    }
    return c.w.take();
}

}  // namespace sub0canvas
