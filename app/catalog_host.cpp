#include "catalog_host.hpp"

#include "cli_util.hpp"
#include "envelope.hpp"

#include "git_ref_document.hpp"
#include "git_source.hpp"

#include "sub0canvas/view_catalog.hpp"

#include <algorithm>
#include <filesystem>
#include <format>

namespace sub0canvas::io {
namespace {

using envelope::Failure;

constexpr std::string_view kCatalogDocument = "views";
constexpr std::string_view kOps = "list, get, publish, heads, closure, changes";
constexpr std::size_t kMaxNames = 256;

struct Asked : envelope::Common
{
    std::string resource, revision, tag, name, since;
    CatalogPublish publish;
    bool expectedGiven = false, withdraw = false;
    std::vector<std::string> ids, known, expressions, additions;
    std::map<std::string, std::string, std::less<>> bindings;
};

std::string rawOf(simdjson::ondemand::value value) { return std::string(std::string_view(value.raw_json())); }

std::vector<std::string> rawList(simdjson::ondemand::value value, const std::string& field)
{
    std::vector<std::string> out;
    for (auto item : value.get_array()) {
        if (out.size() >= kMaxNames) throw Failure{"too-large", field, "too many entries"};
        out.push_back(rawOf(item.value()));
    }
    return out;
}

Asked parse(std::string_view line)
{
    Asked asked;
    envelope::parse(line, kCatalogSchema, asked, [&](const std::string& key, simdjson::ondemand::value value) {
        if (key == "actor") return true;   // the server read it: who is asking is given to this function
        if (key == "resource") asked.resource = envelope::stringValue(value, key);
        else if (key == "revision") { if (!value.is_null()) asked.revision = envelope::stringValue(value, key); }
        else if (key == "tag") asked.tag = envelope::stringValue(value, key);
        else if (key == "name") asked.name = envelope::stringValue(value, key);
        else if (key == "since") asked.since = envelope::stringValue(value, key);
        else if (key == "ids") asked.ids = envelope::stringList(value, key, kMaxNames);
        else if (key == "known") asked.known = envelope::stringList(value, key, kMaxNames);
        else if (key == "expected") {
            asked.expectedGiven = true;
            if (!value.is_null()) asked.publish.expected = envelope::stringValue(value, key);
        } else if (key == "document") { if (!value.is_null()) asked.publish.document = rawOf(value); }
        else if (key == "withdraw") asked.withdraw = envelope::boolValue(value, key);
        else if (key == "dependencies") asked.publish.dependencies = rawList(value, key);
        else if (key == "readers") {
            if (value.is_null()) asked.publish.readers.emplace(std::nullopt);
            else asked.publish.readers.emplace(envelope::stringList(value, key, 32));
        } else if (key == "preserveParent") asked.publish.preserveParent = envelope::boolValue(value, key);
        else if (key == "seed") asked.publish.seed = envelope::boolValue(value, key);
        else if (key == "expressions") asked.expressions = rawList(value, key);
        else if (key == "additions") asked.additions = rawList(value, key);
        else if (key == "bindings") {
            for (auto field : value.get_object()) {
                const std::string id(json::keyOf(field));
                if (asked.bindings.size() >= kMaxNames) throw Failure{"too-large", key, "too many bindings"};
                asked.bindings.insert_or_assign(id, envelope::stringValue(field.value(), key));
            }
        } else return false;
        return true;
    });
    if (!asked.unknown.empty()) throw Failure{"unknown-field", asked.unknown.front(), "catalog fields are fixed"};
    return asked;
}

Failure failure(const CatalogRefusal& refusal) { return {refusal.code, "", refusal.message}; }

/// The catalog's log as read now.
struct Loaded
{
    std::unique_ptr<Store> store;
    MemoryLog batch;

    [[nodiscard]] const ViewCatalogState& state() const
    {
        static const ViewCatalogState none;
        const ViewCatalogState* held = store->state().extIf<ViewCatalogState>();
        return held ? *held : none;
    }
};

std::unique_ptr<Loaded> load(app::GitRefDocument* document, const WriterId& writer = {})
{
    auto out = std::make_unique<Loaded>();
    StoreOptions options;
    options.writer = writer;
    options.sink = &out->batch;
    (void)registerViewCatalogReducers(options.registry);
    out->store = std::make_unique<Store>(std::move(options));
    if (document) {
        auto events = document->replay();
        if (!events) throw Failure{"not-available", "", events.error()};
        out->store->merge(std::move(*events));
    }
    return out;
}

/// The catalog's repository, when there is one.
std::optional<app::GitRefDocument> opened(const std::string& directory)
{
    std::error_code error;
    if (!std::filesystem::exists(app::utf8Path(directory) / "HEAD", error)) return std::nullopt;
    auto document = app::GitRefDocument::open(directory, std::string(kCatalogDocument));
    if (!document) throw Failure{"not-available", "", document.error()};
    return std::move(*document);
}

void writeHead(json::Writer& w, const CatalogDefinition& definition)
{
    w.beginObject().kv("id", definition.id).kv("revision", definition.revision).kv("kind", definition.kind).kv("name", definition.name);
    w.key("tags").beginArray();
    for (const std::string& tag : definition.tags) w.str(tag);
    w.endArray().endObject();
}

}  // namespace

std::string catalogRequest(const std::string& directory, const std::string& actor, std::string_view line)
{
    Asked asked = parse(line);
    json::Writer w;
    const auto finish = [&](const Loaded& loaded) {
        w.key("at").beginObject().kv("frontier", catalogFrontier(loaded.state(), actor).toJson()).endObject();
        envelope::close(w, asked, false);
        return w.take();
    };

    if (asked.op == "publish") {
        if (!asked.expectedGiven && !asked.publish.seed) throw Failure{"bad-request", "expected", "the head you saw, or null"};
        if (asked.withdraw == asked.publish.document.has_value()) throw Failure{"bad-request", "document", "a document to publish, or withdraw: true"};
        std::error_code error;
        if (!std::filesystem::exists(app::utf8Path(directory) / "HEAD", error)) {
            std::filesystem::create_directories(app::utf8Path(directory), error);
            if (!app::runGit(directory, {"init", "--bare", "--quiet"})) throw Failure{"not-available", "", "cannot make the catalog's repository"};
        }
        auto document = opened(directory);
        if (!document) throw Failure{"not-available", "", "the catalog cannot be opened"};
        const auto held = document->lock("catalog");   // one publication at a time, whoever publishes
        if (!held) throw Failure{"not-available", "", held.error()};
        const auto writer = document->writer(actor);
        if (!writer) throw Failure{"not-available", "", writer.error()};
        const auto loaded = load(&*document, *writer);
        asked.publish.id = asked.resource;
        const auto plan = planPublish(loaded->state(), actor, asked.publish);
        if (!plan) throw failure(plan.error());
        if (!plan->payload.empty()) {
            (void)loaded->store->emit(std::string(kViewCatalogKind), asked.resource, plan->payload);
            if (auto appended = document->append(*writer, loaded->batch.events(), plan->restricted); !appended)
                throw Failure{"not-available", "", appended.error()};
        }
        envelope::open(w, kCatalogSchema, asked);
        w.key("document");
        if (plan->definition.empty()) w.null();
        else w.raw(plan->definition);
        return finish(*loaded);
    }

    auto document = opened(directory);
    const auto loaded = load(document ? &*document : nullptr);
    const ViewCatalogState& state = loaded->state();
    envelope::open(w, kCatalogSchema, asked);
    if (asked.op == "list") {
        w.key("entries").beginArray();
        for (const CatalogDefinition* definition : catalogList(state, actor, asked.tag, asked.name)) writeHead(w, *definition);
        w.endArray();
    } else if (asked.op == "get") {
        const auto found = catalogGet(state, asked.resource, asked.revision, actor);
        if (!found) throw failure(found.error());
        w.key("document").raw((*found)->json);
    } else if (asked.op == "heads") {
        const std::set<std::string, std::less<>> known(asked.known.begin(), asked.known.end());
        w.key("heads").beginArray();
        for (const std::string& id : asked.ids) {
            if (const auto found = catalogGet(state, id, {}, actor)) writeHead(w, **found);
            else if (known.contains(id) && couldRead(state, id, actor)) w.beginObject().kv("id", id).kvBool("unavailable", true).endObject();
        }
        w.endArray();
    } else if (asked.op == "closure") {
        std::vector<CatalogDefinition> additions;
        for (const std::string& added : asked.additions) {
            auto read = catalogDefinition(added);
            if (!read) throw failure(read.error());
            additions.push_back(std::move(*read));
        }
        const auto reached = catalogClosure(state, actor, asked.expressions, asked.bindings, additions);
        if (!reached) throw failure(reached.error());
        w.key("references").beginArray();
        for (const CatalogReference& reference : *reached)
            w.beginObject().kv("id", reference.id).kv("asked", reference.asked).kv("revision", reference.definition->revision).endObject();
        w.endArray().key("definitions").beginArray();
        std::set<std::string_view> written;
        for (const CatalogReference& reference : *reached)
            if (written.insert(reference.definition->revision).second) w.raw(reference.definition->json);
        w.endArray();
    } else if (asked.op == "changes") {
        Frontier since;
        if (!asked.since.empty()) {
            auto read = Frontier::fromJson(asked.since);
            if (!read) throw Failure{"bad-cursor", "since", read.error()};
            since = std::move(*read);
        }
        const std::set<std::string, std::less<>> ids(asked.ids.begin(), asked.ids.end()), known(asked.known.begin(), asked.known.end());
        const auto news = catalogNews(state, actor, ids, since, known);
        w.key("entries").beginArray();
        for (const CatalogNews& entry : news) {
            w.beginObject().kv("id", entry.id);
            if (entry.unavailable) w.kvBool("unavailable", true);
            else {
                w.kv("resource", entry.resource).key("revision");
                if (entry.revision.empty()) w.null();
                else w.str(entry.revision);
                if (!entry.previous.empty()) w.kv("previous", entry.previous);
                w.kv("publication", entry.publication);
                if (entry.coalesced) w.kvBool("coalesced", true);
            }
            w.endObject();
        }
        w.endArray().kvBool("coalesced", std::ranges::any_of(news, &CatalogNews::coalesced));
    } else {
        throw Failure{asked.op.empty() ? "bad-request" : "unknown-op", "op", std::format("one of {}", kOps)};
    }
    return finish(*loaded);
}

}  // namespace sub0canvas::io
