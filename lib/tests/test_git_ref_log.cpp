// What the git-ref store must show beyond the shared contract (test_fabric_contract): its history and compare-and-swap, names git accepts, the consistent
// cut over two stores, survival of git's garbage collection, and push and fetch without force. Expected values come from the fabric-ref-1 design.
#include "sub0platform/testing/check.hpp"
#include "git_ref_document.hpp"
#include "temp_repo.hpp"
#include "sub0canvas/canvas_events.hpp"
#include "sub0canvas/content_id.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

using namespace sub0canvas;
namespace fs = std::filesystem;

namespace {

Event event(const WriterId& writer, std::uint64_t lamport, std::string subject, std::string kind = "item.put@1")
{
    Event e;
    e.kind = std::move(kind);
    e.writer = writer;
    e.lamport = lamport;
    e.subject = std::move(subject);
    e.payload = R"({"title":"t","percent":"100%","quote":"a \"b\" & c"})";
    return e;
}

std::vector<std::string> subjects(const std::vector<app::StreamRecord>& records)
{
    std::vector<std::string> out;
    for (const app::StreamRecord& r : records) out.push_back(r.event.subject);
    return out;
}

using Strings = std::vector<std::string>;

}  // namespace

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    const fs::path root = fs::absolute(argv[1]);
    fs::create_directories(root);
    const testsupport::TempRepo repo(root / "work");

    app::GitRefLog log(repo.path(), "refs/sub0canvas/main");
    const WriterId a{"c-1", "agent/Worker_1.x"}, b{"c-1", "agent/worker_1.x"};   // differ by case only
    {   // one commit a batch, each parent the previous tip, and the fixed tool identity
        const std::vector<Event> one{event(a, 1, "one")}, two{event(a, 2, "two"), event(a, 3, "three")};
        CHECK(log.append(a, one).has_value());
        const std::string first = repo.out("rev-parse " + log.refOf(a));
        CHECK(log.append(a, two).has_value());
        CHECK_EQ(repo.out("rev-parse " + log.refOf(a) + "~1"), first);
        CHECK_EQ(repo.out("rev-list --count " + log.refOf(a)), std::string("2"));
        CHECK_EQ(repo.out("log -1 --format=\"%an %ce\" " + log.refOf(a)), std::string("sub0fabric tool@sub0fabric.invalid"));
    }
    {   // names with '/', upper case, '_' and '.' neither collide nor nest, and git accepts every one
        CHECK(log.append(b, std::vector<Event>{event(b, 4, "four")}).has_value());
        CHECK(log.refOf(a) != log.refOf(b));
        CHECK_EQ(log.refOf(a), std::string("refs/sub0canvas/main/c-1/agent_2f_57orker_5f1_2ex"));
        const auto tips = log.tips();
        CHECK(tips.has_value() && tips->size() == 2);
        CHECK_EQ(subjects(*log.read()), (Strings{"one", "two", "three", "four"}));
    }
    {   // a ref moved by someone else between the read and the swap: the append is refused, writes none of its batch, and loses nothing
        app::GitRefLog racing(repo.path(), log.prefix()), winner(repo.path(), log.prefix());
        racing.beforeSwap([&] { CHECK(winner.append(a, std::vector<Event>{event(a, 5, "won")}).has_value()); });
        const auto lost = racing.append(a, std::vector<Event>{event(a, 6, "lost")});
        CHECK(!lost.has_value());
        if (!lost) CHECK(lost.error().starts_with("refused:"));
        CHECK_EQ(subjects(*log.read()), (Strings{"one", "two", "three", "four", "won"}));
    }
    {   // every record survives git gc
        CHECK(repo.git("gc --prune=now --quiet"));
        CHECK_EQ(subjects(*log.read()), (Strings{"one", "two", "three", "four", "won"}));
    }
    {   // two stores, read as one cut: a ref that moves between the two readings makes the reader take the cut again
        auto document = app::GitRefDocument::open(repo.path(), "cut");
        CHECK(document.has_value());
        const auto writer = document->writer("agent/w");
        CHECK(writer.has_value());
        const auto again = document->writer("agent/w");
        CHECK(again.has_value() && *again == *writer);   // the clone's id is made once
        CHECK(document->append(*writer, {event(*writer, 1, "shared-1"), event(*writer, 2, "me", "sub.subscribe@1")}, false).has_value());
        app::GitRefLog shared(repo.path(), document->shared().prefix()), local(repo.path(), document->local().prefix());
        // Between the readings a record lands in the shared store and a later one in the private store.
        const auto seen = document->replay([&] {
            CHECK(shared.append(*writer, std::vector<Event>{event(*writer, 3, "shared-3")}).has_value());
            CHECK(local.append(*writer, std::vector<Event>{event(*writer, 4, "private-4")}).has_value());
        });
        CHECK(seen.has_value());
        if (seen) {
            Strings got;
            for (const Event& e : *seen) got.push_back(e.subject);
            CHECK_EQ(got, (Strings{"shared-1", "me", "shared-3", "private-4"}));
        }
        // sub.* goes to the private store; so does anything about an item that store holds.
        CHECK(document->append(*writer, {event(*writer, 5, "private-4", "item.state@1"), event(*writer, 6, "shared-6")}, false).has_value());
        CHECK_EQ(subjects(*local.read()), (Strings{"me", "private-4", "private-4"}));
        CHECK_EQ(subjects(*shared.read()), (Strings{"shared-1", "shared-3", "shared-6"}));
        // A receipt goes where all it records goes, else it stays private; alone, private.
        CHECK(document->append(*writer, {event(*writer, 7, "shared-7"), event(*writer, 8, "did-7", "command.receipt@1")}, false).has_value());
        CHECK(document->append(*writer, {event(*writer, 9, "private-4", "item.state@1"), event(*writer, 10, "did-9", "command.receipt@1")}, false).has_value());
        CHECK(document->append(*writer, {event(*writer, 11, "did-alone", "command.receipt@1")}, false).has_value());
        CHECK_EQ(subjects(*local.read()), (Strings{"me", "private-4", "private-4", "private-4", "did-9", "did-alone"}));
        CHECK_EQ(subjects(*shared.read()), (Strings{"shared-1", "shared-3", "shared-6", "shared-7", "did-7"}));
    }
    {   // the writer's lock: a second holder waits and then fails naming the lock file
        auto document = app::GitRefDocument::open(repo.path(), "cut");
        auto held = document->lock("agent/w");
        CHECK(held.has_value());
        const auto second = document->lock("agent/w", std::chrono::milliseconds{150});
        CHECK(!second.has_value());
        if (!second) CHECK(second.error().find(".lock") != std::string::npos);
        CHECK(document->lock("agent/other", std::chrono::milliseconds{0}).has_value());
    }
    {   // push without force to a bare repository, fetch into a second clone: equal events, and the shared refspec matches no private ref
        const testsupport::TempRepo bare(root / "bare.git", true), other(root / "other");
        const std::string spec = "refs/sub0canvas/*:refs/sub0canvas/*";
        std::string remote = bare.path();
        for (char& c : remote) if (c == '\\') c = '/';
        CHECK(repo.git("push --quiet \"" + remote + "\" " + spec));
        CHECK(other.git("fetch --quiet \"" + remote + "\" " + spec));
        const app::GitRefLog there(other.path(), "refs/sub0canvas/main");
        const auto fetched = there.read(), here = log.read();
        CHECK(fetched.has_value() && fetched->size() == here->size());
        if (fetched && fetched->size() == here->size())
            for (std::size_t i = 0; i < here->size(); ++i) CHECK((*fetched)[i].event == (*here)[i].event);
        CHECK_EQ(bare.out("for-each-ref refs/sub0canvas-local"), std::string{});
        // A later batch pushes the same way: the ref only moves forward.
        CHECK(log.append(a, std::vector<Event>{event(a, 9, "nine")}).has_value());
        CHECK(repo.git("push --quiet \"" + remote + "\" " + spec));
    }
    {   // canvas edits and their texts stay in the private store, the texts survive git's garbage collection, and a refresh reads only what is new
        auto document = app::GitRefDocument::open(repo.path(), "edits");
        CHECK(document.has_value());
        const auto writer = document->writer("person/p");
        BodyStore& bodies = document->bodies();
        const std::string before = "one\ntwo\n", after = "one\n2\n";
        const auto edit = recordEdit("a.txt", before, after, "person/p", bodies);
        CHECK(edit.has_value() && edit->base == contentId(before) && !edit->ops.empty());
        const auto made = recordEdit("b.txt", std::nullopt, std::string("no end"), "person/p", bodies);
        CHECK(made.has_value() && made->ops.empty());
        Event first = event(*writer, 1, "a.txt", std::string{kCanvasEditKind}), second = event(*writer, 2, "b.txt", std::string{kCanvasEditKind});
        first.payload = canvasEditJson(*edit);
        second.payload = canvasEditJson(*made);
        CHECK(document->replay().has_value());
        CHECK(document->append(*writer, {first}, false).has_value());
        const auto one = document->refresh();
        CHECK(one.has_value() && one->size() == 1 && one->front() == first);
        CHECK(document->append(*writer, {second, event(*writer, 3, "shared")}, false).has_value());
        const auto two = document->refresh();
        CHECK(two.has_value() && two->size() == 2);
        CHECK(document->refresh()->empty());
        CHECK_EQ(subjects(*app::GitRefLog(repo.path(), document->shared().prefix()).read()), (Strings{"shared"}));   // never pushed
        CHECK(repo.git("gc --prune=now --quiet"));
        CHECK(bodies.get(edit->base) == before);
        CHECK(bodies.get(made->result) == std::string("no end"));
        CHECK(!bodies.get(edit->result).has_value());                        // the operations make it; it was never kept
        CHECK(!bodies.get("HEAD").has_value());                              // a content id, not a revision
        Event unheld = event(*writer, 4, "c.txt", std::string{kCanvasEditKind});
        CanvasEdit lost = *edit;
        lost.base = contentId("never kept");
        unheld.payload = canvasEditJson(lost);
        CHECK(!document->append(*writer, {unheld}, false).has_value());       // an edit whose text is not held is refused
        for (const auto& entry : fs::directory_iterator(root / "work" / ".git"))   // and git's report of the refused stream is not left behind
            CHECK(!entry.path().filename().string().starts_with("fast_import_crash_"));
    }
    {   // what is no commit id never reaches git, and a later reading refuses the damage a whole one does
        const auto badAt = log.readAt({{log.refOf(a), "--max-count=1"}});
        CHECK(!badAt.has_value());
        const auto badSince = log.readSince({{log.refOf(a), "--all"}}, {});
        CHECK(!badSince.has_value());
        const auto badFrom = log.readSince({{log.refOf(a), repo.out("rev-parse " + log.refOf(a))}}, {{log.refOf(a), "--not-an-oid"}});
        CHECK(!badFrom.has_value());
        const auto allTips = log.tips();
        CHECK(allTips.has_value());
        const auto fresh = log.readSince(*allTips, {});
        CHECK(fresh.has_value() && !fresh->empty());
        const std::string tip = repo.out("rev-parse " + log.refOf(a)), tree = repo.out("rev-parse " + tip + "^{tree}");
        const std::string make = "-c user.name=Test -c user.email=test@example.test commit-tree " + tree + " -m x";
        const auto headless = log.readSince({{log.refOf(a), repo.out(make)}}, {});   // a stream that starts at a later segment
        CHECK(!headless.has_value() && headless.error().contains("does not continue the stream"));
        const auto merged = log.readSince({{log.refOf(a), repo.out(make + " -p " + tip + " -p " + repo.out("rev-parse " + log.refOf(b)))}}, {{log.refOf(a), tip}});
        CHECK(!merged.has_value() && merged.error().contains("two parents"));
    }
    return finish();
}
