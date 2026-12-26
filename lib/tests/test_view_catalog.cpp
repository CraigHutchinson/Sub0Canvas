// The saved-view catalog (view_catalog.hpp): publications checked against the head and the owner, access checked at every reading, references closed over
// with their bindings, news since a frontier, and the same folded state from a replica that publishes at once.
#include "sub0canvas/view_catalog.hpp"
#include "sub0platform/testing/check.hpp"

#include <cstdint>
#include <format>
#include <string>

using namespace sub0canvas;

namespace {

std::string view(const std::string& id, const std::string& name, const std::string& expression = R"({"op":"empty"})")
{
    return std::format(R"({{"format":"canvas-view-1","id":"{}","kind":"view","name":"{}","tags":["game"],"expression":{}}})", id, name, expression);
}

struct Catalog
{
    explicit Catalog(std::string clone = "c") : clone_(std::move(clone))
    {
        StoreOptions options;
        (void)registerViewCatalogReducers(options.registry);
        store = std::make_unique<Store>(std::move(options));
    }
    const ViewCatalogState& state()
    {
        const auto* held = store->state().extIf<ViewCatalogState>();
        static const ViewCatalogState none;
        return held ? *held : none;
    }
    /// Publishes as `actor`; the refusal's code, or "" and the revision in `revision`.
    std::string publish(const std::string& actor, const CatalogPublish& asked)
    {
        const auto plan = planPublish(state(), actor, asked);
        if (!plan) return plan.error().code;
        if (!plan->payload.empty()) {
            Event e{std::string(kViewCatalogKind), {clone_, actor}, ++clock_, asked.id, {}, plan->payload, {}};
            events.push_back(e);
            (void)store->append(e);
        }
        revision.clear();
        if (!plan->definition.empty()) revision = catalogDefinition(plan->definition)->revision;
        return {};
    }
    std::unique_ptr<Store> store;
    std::vector<Event> events;
    std::string revision, clone_;
    std::uint64_t clock_ = 0;
};

}  // namespace

int main()
{
    Catalog catalog;
    CHECK_EQ(catalog.publish("ann", {.id = "geometry", .document = view("geometry", "  Geometry ")}), std::string{});
    const std::string first = catalog.revision;
    CHECK_EQ(first.size(), std::size_t{40});
    {
        const auto held = catalogGet(catalog.state(), "geometry", {}, "bob");
        CHECK(held && (*held)->name == "Geometry" && (*held)->revision == first);
        // the same definition, however written, is the same revision
        const auto again = catalogDefinition(R"({"tags":["game","game"],"expression":{"op":"empty"},"name":"Geometry","kind":"view","id":"geometry","format":"canvas-view-1"})",
                                             std::optional<std::string>{});
        CHECK(again && again->revision == first);
    }
    CHECK_EQ(catalog.publish("ann", {.id = "geometry", .document = view("geometry", "2")}), std::string("stale-head"));
    CHECK_EQ(catalog.publish("bob", {.id = "geometry", .expected = first, .document = view("geometry", "2")}), std::string("not-found"));
    CHECK_EQ(catalog.publish("ann", {.id = "Bad", .document = view("Bad", "x")}), std::string("bad-request"));
    CHECK_EQ(catalog.publish("ann", {.id = "other", .document = view("geometry", "x")}), std::string("bad-request"));
    CHECK_EQ(catalog.publish("ann", {.id = "nothing"}), std::string("bad-request"));

    const Frontier seen = catalog.store->frontier();
    CHECK(catalogNews(catalog.state(), "bob", {"geometry"}, seen, {}).empty());
    CHECK_EQ(catalog.publish("ann", {.id = "geometry", .expected = first, .document = view("geometry", "2")}), std::string{});
    const std::string second = catalog.revision;
    {
        const auto news = catalogNews(catalog.state(), "bob", {"geometry"}, seen, {});
        CHECK(news.size() == 1 && news[0].revision == second && news[0].previous == first && !news[0].coalesced);
    }
    CHECK_EQ(catalog.publish("ann", {.id = "geometry", .expected = second, .document = view("geometry", "3")}), std::string{});
    const std::string third = catalog.revision;
    {
        const auto news = catalogNews(catalog.state(), "bob", {"geometry"}, seen, {});
        CHECK(news.size() == 1 && news[0].revision == third && news[0].previous.empty() && news[0].coalesced);
    }

    // references close over what they reach, readable only, and no cycle
    const auto reference = [](const std::string& id, const std::string& revision) {
        return std::format(R"({{"op":"ref","id":"{}","revision":"{}"}})", id, revision);
    };
    CHECK_EQ(catalog.publish("ann", {.id = "context", .document = view("context", "Context", std::format(R"({{"op":"union","left":{},"right":{{"op":"empty"}}}})",
                                                                                                          reference("geometry", third)))}),
             std::string{});
    const std::string context = catalog.revision;
    {
        const auto reached = catalogClosure(catalog.state(), "bob", {reference("context", context)});
        CHECK(reached && reached->size() == 2 && (*reached)[1].definition->revision == third);
    }
    CHECK_EQ(catalog.publish("ann", {.id = "dangling", .document = view("dangling", "x", reference("geometry", std::string(40, '0')))}), std::string("not-found"));

    // restricted: the owner and who is named; a reader that knew it is told it is gone
    CHECK_EQ(catalog.publish("ann", {.id = "geometry", .expected = third, .document = view("geometry", "4"), .readers = std::vector<std::string>{"cat"}}),
             std::string{});
    CHECK(!catalogGet(catalog.state(), "geometry", first, "bob"));
    CHECK(catalogGet(catalog.state(), "geometry", first, "cat").has_value());
    CHECK(!catalogClosure(catalog.state(), "bob", {reference("context", context)}));
    CHECK(catalogNews(catalog.state(), "bob", {"geometry"}, seen, {}).empty());
    {
        const auto news = catalogNews(catalog.state(), "bob", {"geometry"}, seen, {"geometry"});
        CHECK(news.size() == 1 && news[0].unavailable);
    }
    CHECK_EQ(catalogList(catalog.state(), "bob", "game", "").size(), std::size_t{1});
    CHECK_EQ(catalogList(catalog.state(), "ann", "game", "CONT").size(), std::size_t{1});

    // withdrawn: no revision is readable, and publishing it again starts from no head
    const std::string fourth = *catalog.state().heads.at("geometry").revision;
    CHECK_EQ(catalog.publish("ann", {.id = "geometry", .expected = fourth}), std::string{});
    CHECK(!catalogGet(catalog.state(), "geometry", first, "ann"));
    CHECK_EQ(catalog.publish("ann", {.id = "geometry", .document = view("geometry", "5"), .readers = std::optional<std::vector<std::string>>{}}), std::string{});
    CHECK(catalogGet(catalog.state(), "geometry", first, "bob").has_value());
    // a seed publishes once
    const std::string head = catalog.revision;
    CHECK_EQ(catalog.publish("bob", {.id = "geometry", .document = view("geometry", "seed"), .seed = true}), std::string{});
    CHECK_EQ(catalog.revision, head);

    // replay is the same state; of two writers that publish a new id at once, the earlier in merge order stands
    Catalog replayed;
    replayed.store->merge(catalog.events);
    CHECK_EQ(replayed.state().heads.at("geometry").revision.value_or(""), head);
    CHECK_EQ(replayed.state().records.size(), catalog.state().records.size());
    Catalog left("a"), right("b");
    CHECK_EQ(left.publish("ann", {.id = "shared", .document = view("shared", "ann's")}), std::string{});
    CHECK_EQ(right.publish("bob", {.id = "shared", .document = view("shared", "bob's")}), std::string{});
    Catalog merged;
    merged.store->merge({right.events[0], left.events[0]});
    CHECK_EQ(merged.state().heads.at("shared").owner, std::string("ann"));
    // a forged revision is not taken
    Catalog forged;
    Event e = left.events[0];
    e.payload.replace(e.payload.find("\"revision\":\"") + 12, 4, "0000");
    forged.store->merge({e});
    CHECK(forged.state().heads.empty());

    {   // a restricted definition: a seed does not hand it out, an import of it into a public view does not copy it, and others learn nothing of it
        Catalog kept;
        CHECK_EQ(kept.publish("ann", {.id = "secret", .document = view("secret", "TOP SECRET"), .readers = std::vector<std::string>{"bob"}}), std::string{});
        const std::string secret = kept.revision;
        const std::string definition = (*catalogGet(kept.state(), "secret", {}, "bob"))->json;
        CHECK_EQ(kept.publish("mallory", {.id = "secret", .document = view("secret", "x"), .seed = true}), std::string("not-found"));
        const auto plan = planPublish(kept.state(), "bob", {.id = "open", .document = view("open", "Open", reference("secret", secret)), .dependencies = {definition}});
        CHECK(plan && !plan->restricted && !plan->payload.contains("TOP SECRET"));
        CHECK(catalogFrontier(kept.state(), "mallory").empty());
        CHECK(!catalogFrontier(kept.state(), "bob").empty());
        CHECK(!couldRead(kept.state(), "secret", "mallory"));
        CHECK(catalogNews(kept.state(), "mallory", {"secret"}, {}, {"secret"}).empty());
    }
    {   // another clone's event plants nothing under another's id, and what cannot be read does not stop the catalog
        Catalog honest;
        CHECK_EQ(honest.publish("ann", {.id = "geometry", .document = view("geometry", "Mine")}), std::string{});
        const std::string real = honest.revision;
        const auto planted = catalogDefinition(view("geometry", "Planted"), std::optional<std::string>{real});
        const auto own = catalogDefinition(view("mine", "Mine too"), std::optional<std::string>{});
        std::string deep = std::string(200, '[') + std::string(200, ']');
        const std::string unreadable = std::format(R"({{"format":"canvas-view-1","id":"mine","kind":"view","name":"d","tags":[],"expression":{{"op":{}}}}})", deep);
        Event forgery{std::string(kViewCatalogKind), {"c2", "mallory"}, 9, "mine", {},
                      std::format(R"({{"previous":null,"revision":"{}","readers":null,"linked":["geometry"],"definitions":[{},{},{}]}})", own->revision,
                                  unreadable, planted->json, own->json), {}};
        (void)honest.store->append(forgery);
        CHECK(catalogGet(honest.state(), "mine", {}, "bob").has_value());
        CHECK(!catalogGet(honest.state(), "geometry", planted->revision, "bob"));
        CHECK_EQ((*catalogGet(honest.state(), "geometry", {}, "bob"))->revision, real);
    }
    {   // a replica without the restricted publication still follows the owner's next public one
        Catalog source;
        CHECK_EQ(source.publish("ann", {.id = "g", .document = view("g", "1")}), std::string{});
        CHECK_EQ(source.publish("ann", {.id = "g", .expected = source.revision, .document = view("g", "2"), .readers = std::vector<std::string>{"bob"}}),
                 std::string{});
        CHECK_EQ(source.publish("ann", {.id = "g", .expected = source.revision, .document = view("g", "3"), .readers = std::optional<std::vector<std::string>>{}}),
                 std::string{});
        Catalog replica;
        replica.store->merge({source.events[0], source.events[2]});
        CHECK_EQ(replica.state().heads.at("g").revision.value_or(""), source.revision);
    }
    {   // Canonical hashing preserves full uint64 precision above 2^53.
        Catalog cat;
        CHECK_EQ(cat.publish("ann", {.id = "u1", .document = view("u1", "a", R"({"op":"empty","n":9007199254740992})")}), std::string{});
        const std::string revA = cat.revision;
        CHECK_EQ(cat.publish("ann", {.id = "u2", .document = view("u2", "a", R"({"op":"empty","n":9007199254740993})")}), std::string{});
        const std::string revB = cat.revision;
        CHECK(!revA.empty() && !revB.empty() && revA != revB);
    }
    return finish();
}
