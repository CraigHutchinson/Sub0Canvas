#include "sub0canvas/activity.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <set>
#include <tuple>

namespace sub0canvas {

namespace {

using namespace std::string_view_literals;

constexpr std::array kActorKinds{"agent"sv, "person"sv, "harness"sv};
constexpr std::array kVerbs{"shown"sv, "read"sv, "edit"sv, "refused"sv, "outline"sv, "check"sv, "raise"sv, "answer"sv, "command"sv};
constexpr std::array kOutcomes{"served"sv, "committed"sv, "refused"sv};

std::string_view subject(const ActivityTouch& touch)
{
    if (touch.targets.empty()) return {};
    const auto& target = touch.targets.front();
    if (!target.blockId.empty()) return target.blockId;
    return target.item.empty() ? target.path : target.item;
}

std::string_view invalid(const ActivityTouch& touch)
{
    if (!std::ranges::contains(kActorKinds, touch.actor.kind) || touch.actor.id.empty()) return "actor needs a kind and id";
    if (touch.part.empty() || touch.attempt < 1 || touch.conversation.part.empty() || touch.conversation.attempt < 1)
        return "part, attempt and conversation are required";
    if (!validActivityVerb(touch.verb)) return "unknown activity verb";
    if (!std::ranges::contains(kOutcomes, touch.outcome)) return "unknown activity outcome";
    for (const auto& target : touch.targets) {
        const bool hasSource = !target.sourceDocument.empty() || !target.sourceVersion.empty();
        if (hasSource && (target.sourceDocument.empty() || target.sourceDocument.size() > 256 || target.sourceDocument.contains('\0') ||
            target.sourceVersion.size() != 40 || target.sourceVersion.find_first_not_of("0123456789abcdef") != std::string::npos ||
            (target.revision.empty() && target.textId.empty()))) return "a source publication requires a document ID, content ID and exact revision or text ID";
        if (!target.item.empty()) {
            if (!target.document.empty() || !target.path.empty() || !target.revision.empty() || !target.textId.empty() ||
                !target.blockId.empty() || target.from != 0 || target.to != 0 || hasSource) return "item and source target fields cannot be mixed";
        } else if (target.path.empty() || target.from < 0 || target.to < target.from || (target.from == 0 && target.to != 0)) {
            return "source target requires a path and a valid optional range";
        }
    }
    return {};
}

void optionalText(json::Writer& value, std::string_view key, std::string_view text)
{
    if (!text.empty()) value.kv(key, text);
}

std::string payload(const ActivityTouch& t)
{
    using json::Writer;
    Writer w;
    w.beginObject().key("actor").beginObject().kv("kind", t.actor.kind).kv("id", t.actor.id);
    optionalText(w, "role", t.actor.role);
    w.endObject().key("conversation").beginObject().kv("part", t.conversation.part).kv("attempt", t.conversation.attempt);
    optionalText(w, "section", t.conversation.section);
    optionalText(w, "session", t.conversation.session);
    w.endObject().kv("part", t.part).kv("attempt", t.attempt);
    optionalText(w, "section", t.section);
    optionalText(w, "call", t.call);
    w.kv("verb", t.verb).key("targets").beginArray();
    for (const auto& target : t.targets) {
        w.beginObject();
        optionalText(w, "document", target.document);
        optionalText(w, "path", target.path);
        optionalText(w, "revision", target.revision);
        optionalText(w, "textId", target.textId);
        optionalText(w, "blockId", target.blockId);
        optionalText(w, "item", target.item);
        if (target.from != 0) w.kv("from", target.from).kv("to", target.to);
        optionalText(w, "sourceDocument", target.sourceDocument);
        optionalText(w, "sourceVersion", target.sourceVersion);
        w.endObject();
    }
    w.endArray().kv("outcome", t.outcome);
    optionalText(w, "because", t.because);
    optionalText(w, "reason", t.reason);
    return w.endObject().take();
}

ActivityActor actor(simdjson::ondemand::value value)
{
    ActivityActor result;
    for (auto f : value.get_object()) {
        const auto key = json::keyOf(f);
        if (key == "kind") result.kind = json::toString(f.value());
        else if (key == "id") result.id = json::toString(f.value());
        else if (key == "role") result.role = json::toString(f.value());
    }
    return result;
}

ActivityConversation conversation(simdjson::ondemand::value value)
{
    ActivityConversation result;
    for (auto f : value.get_object()) {
        const auto key = json::keyOf(f);
        if (key == "part") result.part = json::toString(f.value());
        else if (key == "attempt") result.attempt = f.value().get_int64();
        else if (key == "section") result.section = json::toString(f.value());
        else if (key == "session") result.session = json::toString(f.value());
    }
    return result;
}

ActivityTarget target(simdjson::ondemand::value value)
{
    ActivityTarget result;
    for (auto f : value.get_object()) {
        const auto key = json::keyOf(f);
        if (key == "document") result.document = json::toString(f.value());
        else if (key == "path") result.path = json::toString(f.value());
        else if (key == "revision") result.revision = json::toString(f.value());
        else if (key == "textId") result.textId = json::toString(f.value());
        else if (key == "blockId") result.blockId = json::toString(f.value());
        else if (key == "item") result.item = json::toString(f.value());
        else if (key == "from") result.from = f.value().get_int64();
        else if (key == "to") result.to = f.value().get_int64();
        else if (key == "sourceDocument") result.sourceDocument = json::toString(f.value());
        else if (key == "sourceVersion") result.sourceVersion = json::toString(f.value());
    }
    return result;
}

bool matches(const ActivitySelector& filter, const Event& event, const ActivityTouch& touch)
{
    const auto same = [](const std::string& wanted, const std::string& actual) { return wanted.empty() || wanted == actual; };
    if (!same(filter.run, event.writer.ns) || !same(filter.writer, event.writer.writer) ||
        !same(filter.part, touch.part) || (filter.attempt && *filter.attempt != touch.attempt) ||
        (filter.section && *filter.section != touch.section) || !same(filter.role, touch.actor.role) ||
        !same(filter.actor, touch.actor.id) || !same(filter.conversation, touch.conversation.part) ||
        !same(filter.session, touch.conversation.session) || (!filter.verbs.empty() && !std::ranges::contains(filter.verbs, touch.verb))) return false;
    if (filter.document.empty() && filter.path.empty() && filter.blockId.empty() && filter.item.empty()) return true;
    return std::ranges::any_of(touch.targets, [&](const ActivityTarget& location) {
        return same(filter.document, location.document) && same(filter.path, location.path) &&
               same(filter.blockId, location.blockId) && same(filter.item, location.item);
    });
}

}  // namespace

bool validActivityVerb(std::string_view verb) { return std::ranges::contains(kVerbs, verb); }

std::expected<Event, std::string> makeActivityEvent(WriterId writer, std::uint64_t lamport, std::string time, const ActivityTouch& touch)
{
    if (writer.writer.empty() || lamport == 0) return std::unexpected("activity needs a writer and positive lamport");
    if (const auto error = invalid(touch); !error.empty()) return std::unexpected(std::string(error));
    return Event{std::string(kActivityTouch), std::move(writer), lamport, std::string(subject(touch)), std::move(time), payload(touch), {}};
}

std::expected<ActivityTouch, std::string> readActivityTouch(const Event& event)
{
    if (event.kind != kActivityTouch || event.writer.writer.empty() || event.lamport == 0) return std::unexpected("not an activity touch");
    ActivityTouch t;
    try {
        json::withObject(event.payload, [&](simdjson::ondemand::object& body) {
            for (auto f : body) {
                const auto key = json::keyOf(f);
                auto value = f.value().value();
                if (key == "actor") t.actor = actor(value);
                else if (key == "conversation") t.conversation = conversation(value);
                else if (key == "part") t.part = json::toString(value);
                else if (key == "attempt") t.attempt = value.get_int64();
                else if (key == "section") t.section = json::toString(value);
                else if (key == "call") t.call = json::toString(value);
                else if (key == "verb") t.verb = json::toString(value);
                else if (key == "outcome") t.outcome = json::toString(value);
                else if (key == "because") t.because = json::toString(value);
                else if (key == "reason") t.reason = json::toString(value);
                else if (key == "targets") for (auto location : value.get_array()) t.targets.push_back(target(location.value()));
            }
        });
    } catch (const simdjson::simdjson_error&) {
        return std::unexpected("ill-typed activity payload");
    }
    if (const auto error = invalid(t); !error.empty()) return std::unexpected(std::string(error));
    if (subject(t) != event.subject) return std::unexpected("activity subject does not match the first target");
    return t;
}

ActivityProjection latestActivity(std::span<const Event> ordered, const ActivitySelector& selector,
                                  std::size_t maxScan, std::size_t limit,
                                  const std::function<bool(const Event&, const ActivityTouch&)>& visible)
{
    ActivityProjection result;
    using Lane = std::tuple<WriterId, std::string, std::int64_t, std::string>;
    std::set<Lane> lanes;
    for (auto it = ordered.rbegin(); it != ordered.rend(); ++it) {
        if (result.scanned == maxScan) {
            result.truncated = true;
            break;
        }
        ++result.scanned;
        if (it->kind != kActivityTouch) continue;
        const auto touch = readActivityTouch(*it);
        if (!touch || !matches(selector, *it, *touch) || !visible(*it, *touch)) continue;
        if (!lanes.emplace(it->writer, touch->part, touch->attempt, touch->section).second) continue;
        if (result.latest.size() == limit) {
            result.truncated = true;
            break;
        }
        result.latest.push_back(&*it);
    }
    return result;
}

}  // namespace sub0canvas
