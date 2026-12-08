// CL3 (docs/sessions/capture-and-lifetime.md): planning a scope's removal. Removal must not change what is kept, so a removal is refused while a claim of the
// scope's writers is live, when the scope acts on a subject the kept scopes use, and when a kept item links into it.
#include "sub0platform/testing/check.hpp"
#include "sub0canvas/claims.hpp"
#include "sub0canvas/scope_removal.hpp"
#include "sub0canvas/store.hpp"

#include <cstdint>
#include <string>
#include <vector>

using namespace sub0canvas;

namespace {

Event ev(const std::string& writer, std::uint64_t lamport, const std::string& kind, const std::string& subject, const std::string& payload)
{
    Event e;
    e.kind = kind;
    e.writer = {"p", writer};
    e.lamport = lamport;
    e.subject = subject;
    e.payload = payload;
    return e;
}

Event put(const std::string& writer, std::uint64_t lamport, const std::string& key)
{
    return ev(writer, lamport, "item.put@1", key, R"({"layer":"issues","source":"s","kind":"error","title":"t","detail":""})");
}

ScopeSegment segment(std::vector<Event> events) { return ScopeSegment{"a.ndjson", "p/r1/a1", false, 100, std::move(events)}; }

RemovalPlan plan(std::vector<Event> removed, const std::vector<Event>& kept, Instant now = 2000)
{
    const std::vector<ScopeSegment> segments{segment(std::move(removed))};
    return planScopeRemoval("p/r1/a1", segments, kept, now);
}

}  // namespace

int main()
{
    CHECK_EQ(parentScope("p/r1/a1"), std::string("p/r1"));
    CHECK_EQ(parentScope("p"), std::string());

    const std::vector<Event> kept{put("run", 1, "plan")};
    {
        // Its own items and no claims: allowed, and the plan says what would go.
        const RemovalPlan p = plan({put("att", 2, "att/one"), put("att", 3, "att/two")}, kept);
        CHECK(p.allowed());
        CHECK_EQ(p.events, std::uint64_t{2});
        CHECK_EQ(p.bytes, std::uint64_t{100});
        CHECK_EQ(p.segments.size(), std::size_t{1});
    }
    {
        // A live claim by one of the scope's writers refuses, wherever the claim was written; past its time it does not.
        const Event take = ev("att", 4, "claim.take@1", "p/att:4", R"({"kind":"file","target":"src/a.cpp","mode":"write","at":1000,"ttl":300})");
        for (const bool inParent : {false, true}) {
            std::vector<Event> removed{put("att", 2, "att/one")}, others = kept;
            (inParent ? others : removed).push_back(take);
            CHECK(!plan(removed, others, 1100).allowed());
            CHECK(plan(removed, others, 1300).allowed());
        }
    }
    {
        // The scope acts on a kept item, or a kept scope acts on one of its items: refused.
        CHECK(!plan({ev("att", 2, "item.tag@1", "plan", R"({"tag":"x"})")}, kept).allowed());
        CHECK(!plan({put("att", 2, "att/one")}, {put("run", 1, "plan"), ev("run", 3, "item.tag@1", "att/one", R"({"tag":"x"})")}).allowed());
        // A claim on a kept item changes it, even once released.
        CHECK(!plan({ev("att", 2, "claim.take@1", "p/att:2", R"({"kind":"item","target":"plan","mode":"write","at":1000,"ttl":300})")}, kept).allowed());
    }
    {
        // A kept item links into the scope: refused. A link out of the scope is not.
        const Event into = ev("run", 3, "item.link@2", "plan",
            R"({"kind":"causes","key":"att/one","seen":"0123456789012345678901234567890123456789"})");
        CHECK(!plan({put("att", 2, "att/one")}, {put("run", 1, "plan"), into}).allowed());
        CHECK(plan({put("att", 2, "att/one"), ev("att", 3, "item.link@1", "att/one", R"({"kind":"implements","key":"plan"})")}, kept).allowed());
    }
    {
        // The record: the parent's store names what went and why.
        const RemovalPlan p = plan({put("att", 2, "att/one")}, kept);
        ReducerRegistry registry = ReducerRegistry::core();
        CHECK(registerScopeReducers(registry));
        StoreOptions o;
        o.registry = std::move(registry);
        Store s(std::move(o));
        s.merge({ev("clean", 5, "scope.removed@1", p.scope, scopeRemovedPayload(p, "done with"))});
        const std::vector<RemovedScope> gone = removedScopes(s);
        CHECK_EQ(gone.size(), std::size_t{1});
        if (!gone.empty()) {
            CHECK_EQ(gone[0].scope, std::string("p/r1/a1"));
            CHECK_EQ(gone[0].reason, std::string("done with"));
            CHECK_EQ(gone[0].events, std::uint64_t{1});
            CHECK_EQ(gone[0].bytes, std::uint64_t{100});
        }
    }
    return finish();
}
