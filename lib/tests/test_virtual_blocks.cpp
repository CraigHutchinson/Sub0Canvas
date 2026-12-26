// Volatile regions and scratch blocks (docs/FOLDING.md 4.6 and 16; R-FOLD-14, 30 to 32): blocks the store holds and no source file does.
#include "sub0canvas/claims.hpp"
#include "sub0canvas/composed_source.hpp"
#include "sub0canvas/memory_source.hpp"
#include "sub0canvas/virtual_blocks.hpp"
#include "sub0platform/testing/check.hpp"

#include <memory>
#include <string>

using namespace sub0canvas;

namespace {

// One function body, no marker regions: the work of its two halves is handed to two writers.
const std::string kText = "int total(int n)\n{\n    int sum = 0;\n    sum += first(n);\n    sum += second(n);\n    int extra = 0;\n    extra += third(n);\n"
                          "    extra += fourth(n);\n    return sum + extra;\n}\n";

struct Rig
{
    MemoryLog log;
    std::unique_ptr<Store> store;
    explicit Rig(const std::string& writer = "harness", bool records = true)
    {
        StoreOptions options;
        options.writer = {"run", writer};
        if (records) options.sink = &log;
        CHECK(registerClaimReducers(options.registry));
        CHECK(registerVirtualBlockReducers(options.registry));
        store = std::make_unique<Store>(std::move(options));
    }
};

}  // namespace

int main()
{
    {   // A volatile region folds and opens by name, is claimed, bounds its holder's edits and follows them.
        Rig r;
        Canvas canvas;
        canvas.addFile("a.cpp", kText);
        CHECK(putRegion(*r.store, "a.cpp", kText, "sums", 3, 5).has_value());
        CHECK(putRegion(*r.store, "a.cpp", kText, "extras", 6, 8).has_value());
        CHECK(!putRegion(*r.store, "a.cpp", kText, "cut", 5, 7).has_value());
        CHECK(!putRegion(*r.store, "a.cpp", kText, "bad name", 3, 3).has_value());
        CHECK(!putRegion(*r.store, "a.cpp", kText, "past", 9, 40).has_value());

        const MemorySource::Files files{{"a.cpp", kText}};
        const MemorySource source(files);
        FoldSpec spec{FoldLevel::full, {{"a.cpp", "total/sums", FoldRequestKind::summary, FoldLevel::line}}};
        spec.regions = regionsIn(*r.store, "a.cpp", kText);
        CHECK(spec.regions.size() == 2);
        const auto folded = renderFoldView(foldView(source, {{"worktree", "a.cpp"}}, spec).front().view);
        CHECK(!folded.contains("first(n)") && folded.contains("third(n)"));

        const ClaimPolicy policy = ClaimPolicy::standard();
        // The claims are events of the writer the store speaks for; each writer of this test is named on its request.
        const auto takeAs = [&](const char* who, const char* region) {
            Rig held(who);
            held.store->replay(r.log);
            const auto request = bindClaimRegions(canvas, {TargetKind::region, std::string("a.cpp#") + region, "", "write", {}}, nullptr, held.store.get());
            CHECK(request.has_value());
            if (!request || !takeClaim(*held.store, policy, held.store->writer(), *request, 0).has_value()) return false;
            r.store->merge(held.log.since(0));
            for (const auto& event : held.log.since(0)) r.log.append(event);
            return true;
        };
        CHECK(takeAs("ann", "sums"));
        CHECK(takeAs("ben", "extras"));
        CHECK(!takeAs("cat", "sums"));

        const WriterId ann{"run", "ann"}, ben{"run", "ben"};
        const auto edit = [&](const WriterId& who, int from, int to, const std::string& with) {
            return applyWithinClaims(canvas, {"a.cpp", canvas.revision("a.cpp"), who.writer, {CanvasOp{CanvasOp::Kind::replaceLines, from, to, "", with}}},
                                     *r.store, who, 1);
        };
        CHECK(edit(ann, 4, 4, "    sum += 2 * first(n);\n    sum += 1;\n").ok);       // inside her half, growing it
        const auto crossed = edit(ann, 7, 7, "    extra += 0;\n");                       // lines moved down by one: this is extras'
        CHECK(!crossed.ok && crossed.error.contains("a.cpp#extras"));
        CHECK(edit(ben, 8, 8, "    extra += 3 * third(n);\n").ok);
        const auto outside = edit(ben, 10, 10, "    return 0;\n");
        CHECK(!outside.ok && outside.error.contains("not in a region"));
        const auto across = edit(ann, 6, 7, "    merged();\n");
        CHECK(!across.ok);
        const auto moved = regionsIn(*r.store, "a.cpp", canvas.text("a.cpp"));
        CHECK(moved.size() == 2 && moved[0].first == 3 && moved[0].last == 6 && moved[1].first == 7 && moved[1].last == 9);

        Rig replay("replica", false);
        replay.store->replay(r.log);
        CHECK(regionsIn(*replay.store, "a.cpp", canvas.text("a.cpp")).size() == 2);
        CHECK(dropRegion(*r.store, "a.cpp", "sums").has_value());
        CHECK(!dropRegion(*r.store, "a.cpp", "sums").has_value());
        CHECK(regionsIn(*r.store, "a.cpp", canvas.text("a.cpp")).size() == 1);
    }
    {   // A scratch block says what it is for before it is written, is a file beside the project and in none of it, and is read by its card.
        Rig r;
        CHECK(!createScratch(*r.store, {"shared/clamp.py", "a shared clamp", ""}).has_value());
        CHECK(!createScratch(*r.store, {"shared/clamp.py", "", "two items need it"}).has_value());
        CHECK(createScratch(*r.store, {"shared/clamp.py", "a shared clamp", "two items need it", "lib/clamp.py", {"clamp", "LIMIT"}, "r4"}).has_value());
        CHECK(!createScratch(*r.store, {"shared/clamp.py", "again", "again"}).has_value());
        CHECK(writeScratch(*r.store, "shared/clamp.py", "def clamp(x):\n    return max(0, min(x, 9))\n\ndef helper():\n    pass\n", 0).has_value());

        const ScratchSource scratch(*r.store);
        const MemorySource::Files code{{"app.py", "import x\n"}};
        const MemorySource project(code);
        const auto both = CompositeSource::make({{"", &project}, {"@scratch/", &scratch}});
        CHECK(both.has_value() && both->list("worktree", {}).paths.size() == 2);
        // The project view carries the block's card under its line, without a line of its content being asked for.
        const auto listed = renderFoldView(foldProject(*both, "worktree", "", {FoldLevel::names, {}}).view);
        CHECK(listed.contains("(scratch block shared/clamp.py, open, by run/harness: a shared clamp; why: two items need it; for lib/clamp.py; promised, not declared: LIMIT; "
                               "declared, not promised: helper)"));
        CHECK(!listed.contains("max(0"));
        CHECK(scratch.list("worktree", {}).paths == std::vector<std::string>{"@scratch/shared/clamp.py"});
        const auto view = renderFoldView(foldView(scratch, {{"worktree", "@scratch/shared/clamp.py"}}, {FoldLevel::signatures, {}}).front().view);
        CHECK(view.contains("def clamp(x):"));

        const ScratchBlock* block = findScratch(*r.store, "shared/clamp.py");
        CHECK(block != nullptr);
        if (!block) return finish();
        const ScratchCard card = scratchCard(*block);
        CHECK(card.block->by.writer == "harness" && card.block->why == "two items need it" && card.lines == 5);
        CHECK(card.missing == std::vector<std::string>{"LIMIT"});
        CHECK(card.unpromised == std::vector<std::string>{"helper"});

        CHECK(!setScratchState(*r.store, "shared/clamp.py", ScratchState::integrated, 0).has_value());
        CHECK(setScratchState(*r.store, "shared/clamp.py", ScratchState::ready, 0).has_value());
        CHECK(setScratchState(*r.store, "shared/clamp.py", ScratchState::integrated, 0, "lib/clamp.py").has_value());
        CHECK(!writeScratch(*r.store, "shared/clamp.py", "x = 1\n", 0).has_value());
        CHECK(scratch.list("worktree", {}).paths.empty());
        Rig replay("replica", false);
        replay.store->replay(r.log);
        const ScratchBlock* again = findScratch(*replay.store, "shared/clamp.py");
        CHECK(again != nullptr && again->state == ScratchState::integrated && again->wentTo == "lib/clamp.py" && again->text.contains("helper"));
    }
    {   // Another writer's claim holds a scratch block's text and its end; a record that is not UTF-8 is refused, not accepted and lost.
        Rig r("ann");
        CHECK(!createScratch(*r.store, {"bad.py", "a \xff name", "why"}).has_value());
        CHECK(findScratch(*r.store, "bad.py") == nullptr);
        CHECK(createScratch(*r.store, {"mine.py", "a helper", "one item needs it"}).has_value());
        CHECK(!setScratchState(*r.store, "mine.py", ScratchState::integrated, 0, "lib/\xff.py").has_value());
        const ClaimPolicy policy = ClaimPolicy::standard();
        Rig ben("ben");
        ben.store->replay(r.log);
        CHECK(takeClaim(*ben.store, policy, ben.store->writer(), {TargetKind::block, "@scratch/mine.py", "@scratch/mine.py", "write", 60}, 0).has_value());
        r.store->merge(ben.log.since(0));
        const auto refused = writeScratch(*r.store, "mine.py", "x = 1\n", 1);
        CHECK(!refused.has_value() && refused.error().contains("run/ben"));
        CHECK(!setScratchState(*r.store, "mine.py", ScratchState::discarded, 1).has_value());
        CHECK(writeScratch(*r.store, "mine.py", "x = 1\n", 61).has_value());   // the claim has run out
    }
    {   // Malformed scratch.state@1 must not partially mutate state before failing.
        Rig r("ann");
        CHECK(createScratch(*r.store, {"p.py", "fn", "why"}).has_value());
        const auto beforeSkipped = r.store->state().skipped;
        (void)r.store->emit("scratch.state@1", "p.py", R"({"state":"integrated","wentTo":123})");
        CHECK_EQ(r.store->state().skipped, beforeSkipped + 1);
        const auto* block = findScratch(*r.store, "p.py");
        CHECK(block != nullptr && block->state == ScratchState::open);
    }
    return finish();
}
