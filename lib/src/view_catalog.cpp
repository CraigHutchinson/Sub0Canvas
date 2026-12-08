#include "sub0canvas/view_catalog.hpp"

#include "sub0canvas/content_id.hpp"
#include "json_util.hpp"

#include <algorithm>
#include <cctype>
#include <format>

namespace sub0canvas {
namespace {

using Element = simdjson::dom::element;

std::unexpected<CatalogRefusal> refuse(std::string code, std::string message)
{
    return std::unexpected(CatalogRefusal{std::move(code), std::move(message)});
}
std::unexpected<CatalogRefusal> bad(std::string message) { return refuse("bad-request", std::move(message)); }
std::unexpected<CatalogRefusal> unavailable() { return refuse("not-found", "the resource is unavailable"); }

/// By value: a range-for over `get_object().value()` would walk a reference into a temporary that is already gone (GCC 14).
simdjson::dom::object objectOf(Element value) { return value.get_object().value(); }
simdjson::dom::array arrayOf(Element value) { return value.get_array().value(); }

/// `value` with every object's keys sorted: equal definitions give equal bytes.
void writeCanonical(json::Writer& w, Element value, int depth = 0)
{
    if (depth > 128) throw simdjson::simdjson_error(simdjson::DEPTH_ERROR);
    switch (value.type()) {
    case simdjson::dom::element_type::OBJECT: {
        std::map<std::string_view, Element> members;
        for (const auto field : objectOf(value)) members.insert_or_assign(field.key, field.value);
        w.beginObject();
        for (const auto& [key, member] : members) {
            w.key(key);
            writeCanonical(w, member, depth + 1);
        }
        w.endObject();
        break;
    }
    case simdjson::dom::element_type::ARRAY:
        w.beginArray();
        for (const Element item : arrayOf(value)) writeCanonical(w, item, depth + 1);
        w.endArray();
        break;
    case simdjson::dom::element_type::STRING: w.str(value.get_string().value()); break;
    case simdjson::dom::element_type::INT64: w.num(value.get_int64().value()); break;
    case simdjson::dom::element_type::UINT64: w.num(static_cast<double>(value.get_uint64().value())); break;
    case simdjson::dom::element_type::DOUBLE: w.num(value.get_double().value()); break;
    case simdjson::dom::element_type::BOOL: w.boolean(value.get_bool().value()); break;
    case simdjson::dom::element_type::NULL_VALUE: w.null(); break;
    default: throw simdjson::simdjson_error(simdjson::NUMBER_ERROR);
    }
}

std::string canonical(Element value)
{
    json::Writer w;
    writeCanonical(w, value);
    return w.take();
}

std::optional<Element> member(Element object, std::string_view key)
{
    Element found;
    if (!object.is_object() || object.get_object().value()[key].get(found)) return std::nullopt;
    return found;
}

std::optional<std::string_view> text(Element object, std::string_view key)
{
    const auto found = member(object, key);
    std::string_view value;
    if (!found || found->get_string().get(value)) return std::nullopt;
    return value;
}

/// The model types a definition of kind `model` may be: data each, checked here.
bool validModel(Element model)
{
    if (text(model, "type") != "geometry-index") return false;
    const auto entries = member(model, "entries");
    if (!entries || !entries->is_object()) return false;
    std::size_t count = 0;
    for (const auto field : objectOf(*entries)) {
        std::string_view value;
        if (++count > 128 || !validCatalogId(field.key) || field.value.get_string().get(value) || value.size() > 256) return false;
    }
    return true;
}

bool admits(const CatalogChange& change, std::string_view actor)
{
    return change.writer.writer == actor || !change.readers || std::ranges::find(*change.readers, actor) != change.readers->end();
}

/// Whether publication `i` of one id is `actor`'s to know of: made to them, or taking from them what they could read.
bool tells(const std::vector<CatalogChange>& history, std::size_t i, std::string_view actor)
{
    return admits(history[i], actor) || (i > 0 && admits(history[i - 1], actor));
}

std::string lowered(std::string_view s)
{
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

/// The walk of an expression's references.
struct Closure
{
    const ViewCatalogState& state;
    std::string_view actor;
    const std::map<std::string, std::string, std::less<>>& bindings;
    const std::vector<CatalogDefinition>& additions;
    const CatalogLimits& limits;
    std::vector<CatalogReference> found{};
    std::set<std::string, std::less<>> done{}, visiting{};
    std::size_t nodes = 0;

    std::expected<const CatalogDefinition*, CatalogRefusal> held(std::string_view id, std::string_view revision) const
    {
        for (const CatalogDefinition& added : additions)
            if (added.revision == revision && added.id == id) return &added;
        return catalogGet(state, id, revision, actor);
    }

    std::expected<void, CatalogRefusal> walk(Element node, int depth)
    {
        if (++nodes > 4096) return refuse("too-large", "the selection exceeds the evaluation limit");
        if (depth > limits.referenceDepth) return bad("the selection expression is too deep");
        const auto op = text(node, "op");
        if (!op) return bad("invalid selection expression");
        if (*op == "ref") return reference(node);
        for (const std::string_view side : {"left", "right", "universe", "exclude", "expression"}) {
            if (const auto child = member(node, side)) {
                if (auto walked = walk(*child, depth + 1); !walked) return walked;
            }
        }
        if (const auto layers = member(node, "layers"); layers && layers->is_array()) {
            for (const Element layer : arrayOf(*layers)) {
                for (const std::string_view side : {"expression", "exclude"}) {
                    if (const auto child = member(layer, side)) {
                        if (auto walked = walk(*child, depth + 1); !walked) return walked;
                    }
                }
            }
        }
        return {};
    }

    std::expected<void, CatalogRefusal> reference(Element node)
    {
        const auto id = text(node, "id"), revision = text(node, "revision");
        if (!id || !revision || !validCatalogId(*id)) return bad("invalid immutable reference");
        auto named = held(*id, *revision);
        if (!named) return std::unexpected(named.error());
        const CatalogDefinition* stands = *named;
        if (const auto bound = bindings.find(*id); bound != bindings.end() && stands->kind == "model") {
            auto other = held(*id, bound->second);
            if (!other) return std::unexpected(other.error());
            stands = *other;
        }
        if (std::ranges::none_of(found, [&](const CatalogReference& r) { return r.id == *id && r.asked == *revision; }))
            found.push_back({std::string(*id), std::string(*revision), stands});
        if (done.contains(stands->revision)) return {};
        if (visiting.contains(stands->revision) || visiting.size() >= static_cast<std::size_t>(limits.referenceDepth)) return bad("cyclic or deep view references");
        if (done.size() + visiting.size() >= limits.dependencies) return refuse("too-large", "too many view dependencies");
        visiting.insert(stands->revision);
        simdjson::dom::parser parser;   // its own: the caller's document stays as it is
        Element root;
        if (parser.parse(stands->json).get(root)) return bad("a stored definition cannot be read");
        const auto expression = member(root, "expression");
        if (expression) {
            if (auto walked = walk(*expression, 0); !walked) return walked;
        }
        visiting.erase(stands->revision);
        done.insert(stands->revision);
        return {};
    }
};

}  // namespace

bool validCatalogId(std::string_view id)
{
    const auto plain = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
    return !id.empty() && id.size() <= 80 && plain(id.front()) && std::ranges::all_of(id, [&](char c) { return plain(c) || c == '_' || c == '-'; });
}

std::expected<CatalogDefinition, CatalogRefusal> catalogDefinition(std::string_view source, const std::optional<std::optional<std::string>>& parent,
                                                                   const CatalogLimits& limits)
{
    if (source.size() > 4 * limits.definitionBytes) return refuse("too-large", "the definition exceeds its size limit");
    simdjson::dom::parser parser;
    Element input;
    if (parser.parse(source.data(), source.size()).get(input)) return bad("expected a definition object");
    try {
        const auto id = text(input, "id");
        if (text(input, "format") != "canvas-view-1" || !id || !validCatalogId(*id)) return bad("expected a canvas-view-1 definition and id");
        const auto kind = text(input, "kind");
        if (kind != "view" && kind != "model") return bad("expected a view or a registered model");
        const auto name = text(input, "name");
        if (!name || name->find_first_not_of(" \t\r\n") == std::string_view::npos || name->size() > 128) return bad("invalid name");
        const auto tags = member(input, "tags");
        if (!tags || !tags->is_array()) return bad("invalid tags");
        std::set<std::string> wanted;
        for (const Element tag : arrayOf(*tags)) {
            std::string_view value;
            if (tag.get_string().get(value) || !validCatalogId(value) || wanted.size() >= 32) return bad("invalid tags");
            wanted.insert(std::string(value));
        }
        const auto expression = member(input, "expression");
        if (!expression || !expression->is_object()) return bad("expected a selection expression");
        const auto model = member(input, "model");
        if (kind == "model" && (!model || !validModel(*model))) return bad("expected a registered view input model");

        CatalogDefinition out;
        out.id = *id;
        out.kind = *kind;
        const auto first = name->find_first_not_of(" \t\r\n"), last = name->find_last_not_of(" \t\r\n");
        out.name = name->substr(first, last - first + 1);
        out.tags.assign(wanted.begin(), wanted.end());
        std::optional<std::string> before;
        if (parent) before = *parent;
        else if (const auto named = text(input, "parent")) before = std::string(*named);

        // Members in the sorted order of the canonical form.
        const auto write = [&](const std::string& revision) {
            json::Writer w;
            w.beginObject().key("expression");
            writeCanonical(w, *expression);
            w.kv("format", "canvas-view-1").kv("id", out.id).kv("kind", out.kind);
            if (kind == "model") {
                w.key("model");
                writeCanonical(w, *model);
            }
            w.kv("name", out.name).key("parent");
            if (before) w.str(*before);
            else w.null();
            if (!revision.empty()) w.kv("revision", revision);
            w.key("tags").beginArray();
            for (const std::string& tag : out.tags) w.str(tag);
            w.endArray().endObject();
            return w.take();
        };
        const std::string unnamed = write({});
        if (unnamed.size() > limits.definitionBytes) return refuse("too-large", "the definition exceeds its size limit");
        out.revision = contentId(unnamed);
        out.json = write(out.revision);
        return out;
    } catch (const simdjson::simdjson_error&) {
        return bad("the definition cannot be read");
    }
}

bool registerViewCatalogReducers(ReducerRegistry& registry)
{
    return registry.add(std::string{kViewCatalogKind}, [](StoreState& s, const Event& e) {
        simdjson::dom::parser parser;
        Element payload;
        if (parser.parse(e.payload).get(payload) || !payload.is_object() || !validCatalogId(e.subject)) { ++s.skipped; return; }
        ViewCatalogState& state = s.ext<ViewCatalogState>();
        ++state.publications;
        const std::string previous(text(payload, "previous").value_or(""));
        const std::string revision(text(payload, "revision").value_or(""));
        const auto held = state.heads.find(e.subject);
        const std::string current = held == state.heads.end() ? std::string{} : held->second.revision.value_or("");
        const bool stale = previous != current && (previous.empty() || state.records.contains(previous));
        if (stale || (held != state.heads.end() && held->second.owner != e.writer.writer)) return;

        std::set<std::string, std::less<>> installs;   // the dependencies' ids
        if (const auto linked = member(payload, "linked"); linked && linked->is_array()) {
            for (const Element item : arrayOf(*linked)) {
                std::string_view id;
                if (!item.get_string().get(id) && !state.heads.contains(id)) installs.emplace(id);
            }
        }

        std::map<std::string, CatalogDefinition, std::less<>> given;   // by revision, as computed here
        if (const auto definitions = member(payload, "definitions"); definitions && definitions->is_array()) {
            for (const Element item : arrayOf(*definitions)) {
                try {   // another clone wrote this: what cannot be read is left out, never thrown
                    auto read = catalogDefinition(canonical(item));
                    if (read && (read->id == e.subject || installs.contains(read->id))) given.insert_or_assign(read->revision, std::move(*read));
                } catch (const simdjson::simdjson_error&) {
                }
            }
        }
        if (!revision.empty()) {
            const auto own = [&](const auto& held) {
                const auto found = held.find(revision);
                return found != held.end() && found->second.id == e.subject;
            };
            if (!own(given) && !own(state.records)) { ++s.skipped; return; }
        }
        for (const auto& [id, definition] : given) state.records.try_emplace(id, definition);

        std::optional<std::vector<std::string>> readers;
        if (const auto listed = member(payload, "readers"); listed && listed->is_array()) {
            readers.emplace();
            for (const Element reader : arrayOf(*listed)) {
                std::string_view value;
                if (!reader.get_string().get(value)) readers->push_back(std::string(value));
            }
        }
        const auto head = [&](const std::string& id, const std::string& now, const std::string& before) {
            const auto record = now.empty() ? state.records.end() : state.records.find(now);
            CatalogHead& at = state.heads[id];
            at.owner = e.writer.writer;
            at.readers = readers;
            if (record != state.records.end()) at.resource = record->second.kind;
            at.revision = now.empty() ? std::optional<std::string>{} : now;
            state.changes[id].push_back({e.writer, e.lamport, before, now, readers});
        };
        head(e.subject, revision, previous);
        // Dependencies installed with it, under ids never published before.
        for (const std::string& id : installs) {
            for (const auto& [now, definition] : given) {
                if (definition.id == id && !state.heads.contains(id)) head(id, now, {});
            }
        }
    });
}

bool mayRead(const ViewCatalogState& state, std::string_view id, std::string_view actor)
{
    const auto head = state.heads.find(id);
    if (head == state.heads.end()) return false;
    return head->second.owner == actor || !head->second.readers || std::ranges::find(*head->second.readers, actor) != head->second.readers->end();
}

bool couldRead(const ViewCatalogState& state, std::string_view id, std::string_view actor)
{
    const auto history = state.changes.find(id);
    return history != state.changes.end() && std::ranges::any_of(history->second, [&](const CatalogChange& c) { return admits(c, actor); });
}

Frontier catalogFrontier(const ViewCatalogState& state, std::string_view actor)
{
    Frontier out;
    for (const auto& [id, history] : state.changes) {
        for (std::size_t i = 0; i < history.size(); ++i)
            if (tells(history, i, actor)) out.raise(history[i].writer, history[i].lamport);
    }
    return out;
}

std::expected<const CatalogDefinition*, CatalogRefusal> catalogGet(const ViewCatalogState& state, std::string_view id, std::string_view revision,
                                                                   std::string_view actor)
{
    if (!mayRead(state, id, actor)) return unavailable();
    const CatalogHead& head = state.heads.find(id)->second;
    if (!head.revision) return unavailable();
    const auto found = state.records.find(revision.empty() ? std::string_view(*head.revision) : revision);
    if (found == state.records.end() || found->second.id != id) return unavailable();
    return &found->second;
}

std::vector<const CatalogDefinition*> catalogList(const ViewCatalogState& state, std::string_view actor, std::string_view tag, std::string_view name)
{
    std::vector<const CatalogDefinition*> out;
    for (const auto& [id, head] : state.heads) {
        const auto found = catalogGet(state, id, {}, actor);
        if (!found) continue;
        if (!tag.empty() && std::ranges::find((*found)->tags, tag) == (*found)->tags.end()) continue;
        if (!name.empty() && !lowered((*found)->name).contains(lowered(name))) continue;
        out.push_back(*found);
    }
    return out;
}

std::expected<CatalogPlan, CatalogRefusal> planPublish(const ViewCatalogState& state, std::string_view actor, const CatalogPublish& asked,
                                                       const CatalogLimits& limits)
{
    if (!validCatalogId(asked.id)) return bad("invalid id");
    const auto previous = state.heads.find(asked.id);
    const bool known = previous != state.heads.end();
    const std::optional<std::string> head = known ? previous->second.revision : std::nullopt;
    if (asked.seed && known) {
        if (!mayRead(state, asked.id, actor)) return unavailable();
        const auto record = head ? state.records.find(*head) : state.records.end();
        return CatalogPlan{{}, record == state.records.end() ? std::string{} : record->second.json, false};
    }
    if (known && previous->second.owner != actor) return unavailable();
    if (asked.expected != head) return refuse("stale-head", "the published head changed: refresh before publishing");
    if (state.publications >= limits.publications) return refuse("too-large", "the catalog is full");
    std::optional<std::vector<std::string>> readers = known ? previous->second.readers : std::nullopt;
    if (asked.readers) readers = *asked.readers;
    if (readers && (readers->size() > 32 || !std::ranges::all_of(*readers, [](const std::string& r) { return validCatalogId(r); }))) return bad("invalid readers");
    if (!asked.document && !known) return bad("cannot withdraw an unknown resource");

    std::optional<CatalogDefinition> item;
    std::vector<CatalogDefinition> additions;
    std::vector<std::string> linked;
    if (asked.document) {
        auto read = asked.preserveParent ? catalogDefinition(*asked.document, {}, limits) : catalogDefinition(*asked.document, head, limits);
        if (!read) return std::unexpected(read.error());
        item = std::move(*read);
        if (item->id != asked.id) return bad("the definition's id differs from the publication's");
        if (asked.preserveParent) {
            simdjson::dom::parser parser;
            Element given;
            if (parser.parse(*asked.document).get(given) || text(given, "revision") != item->revision) return bad("definition digest mismatch");
        }
        if (asked.dependencies.size() > limits.packageDefinitions) return bad("invalid dependency package");
        for (const std::string& imported : asked.dependencies) {
            auto checked = catalogDefinition(imported, {}, limits);
            if (!checked) return std::unexpected(checked.error());
            simdjson::dom::parser parser;
            Element given;
            if (parser.parse(imported).get(given) || text(given, "revision") != checked->revision) return bad("definition digest mismatch");
            if (checked->id == item->id) return bad("an import cannot install its own history as dependencies");
            if (state.heads.contains(checked->id)) {
                if (auto held = catalogGet(state, checked->id, checked->revision, actor); !held) return std::unexpected(held.error());
            } else {
                for (const CatalogDefinition& other : additions) {
                    if (other.id == checked->id && other.revision != checked->revision)
                        return bad("register multiple revisions of a dependency before importing this package");
                }
                if (std::ranges::find(linked, checked->id) == linked.end()) linked.push_back(checked->id);
            }
            additions.push_back(std::move(*checked));
        }
        simdjson::dom::parser parser;
        Element root;
        if (parser.parse(item->json).get(root)) return bad("the definition cannot be read");
        const auto expression = member(root, "expression");
        auto reached = catalogClosure(state, actor, {canonical(*expression)}, {}, additions, limits);
        if (!reached) return std::unexpected(reached.error());
        for (const CatalogDefinition& added : additions) {
            if (std::ranges::none_of(*reached, [&](const CatalogReference& r) { return r.definition->revision == added.revision; }))
                return bad("the package contains unrelated definitions");
        }
    }

    json::Writer w;
    w.beginObject().key("previous");
    if (head) w.str(*head);
    else w.null();
    w.key("revision");
    if (item) w.str(item->revision);
    else w.null();
    w.key("readers");
    if (readers) {
        w.beginArray();
        for (const std::string& reader : *readers) w.str(reader);
        w.endArray();
    } else w.null();
    w.key("linked").beginArray();
    for (const std::string& id : linked) w.str(id);
    w.endArray().key("definitions").beginArray();
    if (item) {
        // Only what is new: one already published may be restricted, and this publication need not be.
        for (const CatalogDefinition& added : additions)
            if (!state.heads.contains(added.id)) w.raw(added.json);
        w.raw(item->json);
    }
    w.endArray().endObject();
    return CatalogPlan{w.take(), item ? item->json : std::string{}, readers.has_value()};
}

std::expected<std::vector<CatalogReference>, CatalogRefusal> catalogClosure(const ViewCatalogState& state, std::string_view actor,
                                                                           const std::vector<std::string>& expressions,
                                                                           const std::map<std::string, std::string, std::less<>>& bindings,
                                                                           const std::vector<CatalogDefinition>& additions, const CatalogLimits& limits)
{
    Closure closure{state, actor, bindings, additions, limits};
    for (const std::string& expression : expressions) {
        simdjson::dom::parser parser;
        Element root;
        if (parser.parse(expression).get(root)) return bad("invalid selection expression");
        if (auto walked = closure.walk(root, 0); !walked) return std::unexpected(walked.error());
    }
    return std::move(closure.found);
}

std::vector<CatalogNews> catalogNews(const ViewCatalogState& state, std::string_view actor, const std::set<std::string, std::less<>>& ids,
                                    const Frontier& since, const std::set<std::string, std::less<>>& known)
{
    std::vector<CatalogNews> out;
    for (const std::string& id : ids) {
        const auto history = state.changes.find(id);
        if (history == state.changes.end()) continue;
        const CatalogChange* last = nullptr;
        std::size_t unseen = 0;
        for (std::size_t i = 0; i < history->second.size(); ++i) {
            const CatalogChange& change = history->second[i];
            if (change.lamport <= since.seen(change.writer) || !tells(history->second, i, actor)) continue;
            last = &change;
            ++unseen;
        }
        if (!last) continue;
        if (!mayRead(state, id, actor)) {
            if (known.contains(id)) out.push_back({.id = id, .unavailable = true});
            continue;
        }
        CatalogNews news{.id = id};
        news.resource = state.heads.find(id)->second.resource;
        news.revision = last->revision;
        news.coalesced = unseen > 1;
        if (!news.coalesced) news.previous = last->previous;
        news.publication = contentId(std::format("{}\n{}/{}\n{}", id, last->writer.ns, last->writer.writer, last->lamport));
        out.push_back(std::move(news));
    }
    return out;
}

}  // namespace sub0canvas
