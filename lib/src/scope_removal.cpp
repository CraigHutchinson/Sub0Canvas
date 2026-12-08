#include "sub0canvas/scope_removal.hpp"

#include "json_util.hpp"

#include <cstdint>
#include <format>
#include <set>

namespace sub0canvas {

namespace {

constexpr std::string_view kRemoved = "scope.removed@1";

struct Removals
{
    std::vector<RemovedScope> scopes;
};

}  // namespace

std::string parentScope(std::string_view scope)
{
    const std::size_t slash = scope.rfind('/');
    return slash == std::string_view::npos ? std::string{} : std::string{scope.substr(0, slash)};
}

RemovalPlan planScopeRemoval(std::string_view scope, std::span<const ScopeSegment> removed, std::span<const Event> kept, Instant now, const ClaimPolicy& policy)
{
    RemovalPlan plan;
    plan.scope = std::string{scope};
    std::vector<Event> all(kept.begin(), kept.end());
    std::set<std::string> removedSubjects, keptSubjects;
    std::set<WriterId> writers;
    for (const ScopeSegment& s : removed) {
        plan.segments.push_back({s.name, s.scope, s.sealed, s.bytes, {}});
        plan.events += s.events.size();
        plan.bytes += s.bytes;
        for (const Event& e : s.events) {
            removedSubjects.insert(e.subject);
            writers.insert(e.writer);
            all.push_back(e);
        }
    }
    for (const Event& e : kept) keptSubjects.insert(e.subject);

    ReducerRegistry registry = ReducerRegistry::core();
    (void)registerClaimReducers(registry, policy);   // a fresh registry: none of the kinds is taken
    StoreOptions options;
    options.registry = std::move(registry);
    Store whole(std::move(options));
    whole.merge(all);

    for (const Event& e : all) {
        if (e.kind != "claim.take@1") continue;
        const Claim* claim = findClaim(whole, e.subject);
        if (claim && claim->status == ClaimStatus::live && claim->expires > now && writers.contains(claim->holder))
            plan.refusals.push_back(std::format("held: claim {} on {} is live until {}", claim->id, claim->target, claim->expires));
    }
    for (const ScopeSegment& s : removed)
        for (const Event& e : s.events) {
            if (e.kind != "claim.take@1") continue;
            const Claim* claim = findClaim(whole, e.subject);
            if (claim && claim->kind == TargetKind::item && keptSubjects.contains(claim->target))
                plan.refusals.push_back(std::format("shared: claim {} acts on the kept item {}", claim->id, claim->target));
        }
    for (const std::string& subject : removedSubjects)
        if (keptSubjects.contains(subject)) plan.refusals.push_back(std::format("shared: {} is used by this scope and by a kept one", subject));
    for (const std::string& key : keptSubjects) {
        const StoredItem* item = whole.item(key);
        if (!item) continue;
        for (const Link& link : item->links)
            if (removedSubjects.contains(link.key) && !keptSubjects.contains(link.key))
                plan.refusals.push_back(std::format("referenced: {} links ({}) to {}", key, link.kind, link.key));
    }
    return plan;
}

std::string scopeRemovedPayload(const RemovalPlan& plan, std::string_view reason)
{
    json::Writer w;
    w.beginObject().kv("reason", reason).kv("events", static_cast<std::int64_t>(plan.events)).kv("bytes", static_cast<std::int64_t>(plan.bytes)).endObject();
    return w.take();
}

bool registerScopeReducers(ReducerRegistry& registry)
{
    return registry.add(std::string{kRemoved}, [](StoreState& state, const Event& e) {
        RemovedScope r;
        r.scope = e.subject;
        r.at = {e.writer, e.lamport, e.time};
        try {
            json::withObject(e.payload, [&](simdjson::ondemand::object& obj) {
                for (auto f : obj) {
                    const std::string key{json::keyOf(f)};
                    auto v = f.value();
                    if (key == "reason") r.reason = json::toString(v);
                    else if (key == "events") r.events = v.get_uint64();
                    else if (key == "bytes") r.bytes = v.get_uint64();
                }
            });
        } catch (const simdjson::simdjson_error&) {
            ++state.skipped;
            return;
        }
        state.ext<Removals>().scopes.push_back(std::move(r));
    });
}

std::vector<RemovedScope> removedScopes(const Store& store)
{
    const Removals* removals = store.state().extIf<Removals>();
    return removals ? removals->scopes : std::vector<RemovedScope>{};
}

}  // namespace sub0canvas
