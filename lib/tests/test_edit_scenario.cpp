// The `comment-survives-edit` scenario (docs/AUTHORING.md section 6) on the server's protocols, with a fixed clock and confirmation names: a person
// comments on a line, an agent reads the file, changes it, replies and settles the comment, and the comment is found at the changed text. Then what an
// edit refuses, that asking twice does it once (after a restart too), and what happens when the file or the process moves under it.
#include "document_editor.hpp"
#include "git_ref_document.hpp"
#include "review_host.hpp"
#include "worktree_write.hpp"
#include "sub0canvas/memory_source.hpp"
#include "sub0canvas/outline.hpp"
#include "serve_host.hpp"
#include "sub0canvas/content_id.hpp"
#include "sub0platform/testing/check.hpp"
#include "temp_repo.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>

using namespace sub0canvas;
namespace fs = std::filesystem;

namespace {

#define CHECK_HAS(answer, part)                                                                                                   \
    do {                                                                                                                          \
        const std::string _a = (answer), _p = (part);                                                                             \
        if (_a.find(_p) == std::string::npos) { std::fprintf(stderr, "%s:%d: missing %s\n in %s\n", __FILE__, __LINE__, _p.c_str(), _a.c_str()); ++gFailures; } \
    } while (0)

std::string member(const std::string& json, const std::string& name)
{
    const auto key = '"' + name + "\":\"";
    const auto at = json.find(key);
    if (at == json.npos) return {};
    const auto from = at + key.size();
    return json.substr(from, json.find('"', from) - from);
}

std::string read(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

/// One person's or agent's connection: its own server over the same repository, a session and a view of the working tree.
struct Client
{
    Client(const std::string& repo, const std::string& actor, Instant& clock)
        : host({.repos = {{"self", repo}}, .actor = actor, .clock = [&clock] { return clock; },
                .nonce = [actor, n = 0]() mutable { return std::format("{}-{}", actor, ++n); }})
    {
        session = member(host.handle(R"({"schema":"session-1","op":"open"})"), "session");
        view = open("worktree");
    }
    std::string open(const std::string& pin)
    {
        return member(host.handle(std::format(R"({{"schema":"session-1","op":"view.open","session":"{}","repo":"self","pin":"{}"}})", session, pin)), "view");
    }
    /// `members` after the schema, session and view.
    std::string ask(const std::string& schema, const std::string& members)
    {
        return host.handle(std::format(R"({{"schema":"{}","session":"{}","view":"{}",{}}})", schema, session, view, members));
    }
    std::string textId(const std::string& path) { return member(ask("query-1", std::format(R"("op":"file","path":"{}")", path)), "textId"); }
    /// Prepares and makes one edit, as a client does.
    std::string edit(const std::string& requestId, const std::string& command)
    {
        const std::string prepared = ask("session-1", std::format(R"("op":"prepare","command":"document.edit","requestId":"{}","request":{{"schema":"session-1","op":"edit",{}}})",
                                                                  requestId, command));
        if (prepared.find(R"("ok":true)") == std::string::npos) return prepared;
        return ask("session-1", std::format(R"("op":"edit","requestId":"{}","confirmation":"{}",{})", requestId, member(prepared, "confirmation"), command));
    }

    io::ServeHost host;
    std::string session, view;
};

std::string replacing(const std::string& path, const std::string& base, const std::string& quote, const std::string& with)
{
    return std::format(R"("path":"{}","base":{{"textId":"{}"}},"ops":[{{"op":"replaceText","quote":"{}","with":"{}"}}])", path, base, quote, with);
}

std::string lines(const std::string& base, int line, const std::string& with)
{
    return std::format(R"("path":"docs/X.md","base":{{"textId":"{}"}},"ops":[{{"op":"replaceLines","from":{},"to":{},"with":"{}"}}])", base, line, line, with);
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    const fs::path root = fs::absolute(argv[1]);
    const testsupport::TempRepo repo(root);
    CHECK(repo.git("config core.autocrlf false"));
    const fs::path file = root / "docs" / "X.md";
    fs::create_directories(file.parent_path());
    const std::string first = "# Design\n\nText.\n\n## Open questions\n\nThere are five open questions.\n\n## Next\n\nMore.\n";
    std::ofstream(file, std::ios::binary) << first;
    std::ofstream(root / ".gitignore", std::ios::binary) << "secret.env\n";
    std::ofstream(root / "secret.env", std::ios::binary) << "KEY=1\n";
    CHECK(repo.git("add -A"));
    CHECK(repo.git("-c user.name=t -c user.email=t@example.test commit --quiet -m one"));
    const std::string head = repo.out("rev-parse HEAD");

    Instant clock = 1'900'000'000;
    Client owner(repo.path(), "person/owner", clock), agent(repo.path(), "agent/a", clock);
    CHECK(!owner.view.empty() && !agent.view.empty());

    // the manifest says what may be done, and how it is confirmed
    CHECK_HAS(agent.ask("session-1", R"("op":"commands")"),
              R"("commands":[{"id":"document.edit","schema":"session-1","op":"edit","class":"steer","confirm":{"title":"Change this file?","show":["path","ops"]},"available":true}])");

    // a person comments on the line; the agent's inbox has it
    const auto anchor = app::lineAnchor(repo.path(), "docs/X.md", 7);
    CHECK(anchor.has_value());
    if (!anchor) return finish();
    CHECK_HAS(agent.ask("review-1", R"("op":"subscribe","sub":"a")"), R"("ok":true)");
    const std::string commented = owner.ask("review-1", std::format(R"("op":"comment","body":"Answer question 2 here.","anchor":{})", *anchor));
    CHECK_HAS(commented, R"("ok":true)");
    const std::string key = member(commented, "key");
    CHECK_HAS(agent.ask("review-1", R"("op":"inbox","sub":"a")"), R"("counts":{"items":1,)");

    // the agent reads the file and changes it: asked for, confirmed, recorded, written
    const std::string base = agent.textId("docs/X.md");
    CHECK_EQ(base, contentId(first));
    const std::string change = replacing("docs/X.md", base, "five open questions", "six open questions");
    CHECK_HAS(agent.ask("session-1", R"("op":"edit","requestId":"scenario-edit-0001",)" + change), R"("code":"confirmation-required")");
    CHECK_EQ(read(file), first);
    const std::string edited = agent.edit("scenario-edit-0001", change);
    const std::string second = "# Design\n\nText.\n\n## Open questions\n\nThere are six open questions.\n\n## Next\n\nMore.\n";
    CHECK_EQ(read(file), second);
    CHECK_HAS(edited, std::format(R"("at":{{"revisionId":"{}","worktree":true}},"path":"docs/X.md","textId":"{}","rebased":false,"event":{{"writer":"agent/a")",
                                  head, contentId(second)));
    CHECK_HAS(agent.ask("review-1", std::format(R"("op":"reply","to":"{}","body":"Added question 6.")", key)), R"("ok":true)");
    CHECK_HAS(agent.ask("review-1", std::format(R"("op":"state","key":"{}","state":"done","reason":"answered")", key)), R"("ok":true)");

    // the person finds the comment done, and placed at the text as it is now
    const std::string listed = owner.ask("review-1", R"("op":"list")");
    CHECK_HAS(listed, R"("state":"done")");
    CHECK_HAS(listed, R"("at":"docs/X.md:7")");
    CHECK_HAS(listed, R"("placement":)");
    CHECK(listed.find("text gone") == std::string::npos);

    // what is edited is private: the shared log holds the review, never the file's text
    CHECK_HAS(repo.out("for-each-ref refs/sub0canvas-local"), "agent");
    CHECK(!repo.out("log --glob=refs/sub0canvas --format=%H -S\"Answer question 2\"").empty());
    CHECK(repo.out("log --glob=refs/sub0canvas --format=%H -S\"six open questions\"").empty());

    // asked again, it answers what it did, and does nothing, in this server and in a new one
    const std::string again = agent.ask("session-1", R"("op":"edit","requestId":"scenario-edit-0001",)" + change);
    CHECK_HAS(again, R"("rebased":false)");
    CHECK_HAS(again, R"("replayed":true)");
    Client restarted(repo.path(), "agent/a", clock);
    CHECK_HAS(restarted.ask("session-1", R"("op":"edit","requestId":"scenario-edit-0001",)" + change), R"("replayed":true)");
    CHECK_HAS(restarted.ask("session-1", R"("op":"edit","requestId":"scenario-edit-0001",)" + replacing("docs/X.md", base, "Text.", "Other.")),
              R"("code":"request-id-reused")");
    CHECK_EQ(read(file), second);

    // an edit made against the earlier text is carried over what changed since, unless they meet
    CHECK_HAS(restarted.edit("scenario-edit-0002", replacing("docs/X.md", base, "More.", "Much more.")), R"("rebased":true)");
    CHECK_HAS(read(file), "six open questions.\n\n## Next\n\nMuch more.\n");
    CHECK_HAS(restarted.edit("scenario-edit-0003", lines(base, 7, "Seven.")), R"("code":"conflict")");
    // and over a change made outside the server
    const std::string third = read(file);
    std::ofstream(file, std::ios::binary) << "# The design" << third.substr(third.find('\n'));
    CHECK_HAS(restarted.edit("scenario-edit-0004", replacing("docs/X.md", contentId(third), "Text.", "Prose.")), R"("rebased":true)");
    CHECK_HAS(read(file), "# The design\n\nProse.\n");

    // refusals change nothing
    const std::string now = restarted.textId("docs/X.md"), kept = read(file);
    CHECK_HAS(restarted.edit("scenario-edit-0005", replacing("docs/X.md", now, "o", "0")), R"("code":"ambiguous-address")");
    CHECK_HAS(restarted.edit("scenario-edit-0006", replacing("docs/X.md", now, "absent", "0")), R"("code":"not-found","field":"ops")");
    CHECK_HAS(restarted.edit("scenario-edit-0007", replacing("docs/X.md", contentId("never"), "Prose.", "0")), R"("code":"stale-base")");
    CHECK_HAS(restarted.edit("scenario-edit-0008", replacing("secret.env", contentId("KEY=1\n"), "1", "2")), R"("code":"not-found","field":"path")");
    CHECK_HAS(restarted.edit("scenario-edit-0009", replacing("../outside", now, "a", "b")), R"("code":"bad-request","field":"path")");
    CHECK_HAS(restarted.edit("short", replacing("docs/X.md", now, "Prose.", "0")), R"("code":"bad-request","field":"requestId")");
    CHECK_EQ(read(file), kept);
    CHECK_EQ(read(root / "secret.env"), std::string("KEY=1\n"));
    // a confirmation is for one request
    const std::string prepared = restarted.ask("session-1", std::format(
        R"("op":"prepare","command":"document.edit","requestId":"scenario-edit-0010","request":{{"schema":"session-1","op":"edit",{}}})",
        replacing("docs/X.md", now, "Prose.", "Verse.")));
    CHECK_HAS(prepared, R"("summary":{"title":"Change this file?","show":{"path":"docs/X.md","ops":[{"op":"replaceText")");
    CHECK_HAS(restarted.ask("session-1", std::format(R"("op":"edit","requestId":"scenario-edit-0010","confirmation":"{}",{})",
                                                     member(prepared, "confirmation"), replacing("docs/X.md", now, "Prose.", "Song."))),
              R"("code":"confirmation-stale")");
    // a commit is not editable, and a server for nobody changes nothing
    const std::string worktree = restarted.view;
    restarted.view = restarted.open("HEAD");
    CHECK_HAS(restarted.edit("scenario-edit-0011", replacing("docs/X.md", now, "Prose.", "0")), R"("code":"not-editable","field":"view")");
    restarted.view = worktree;
    Client nobody(repo.path(), "", clock);
    CHECK_HAS(nobody.ask("session-1", R"("op":"commands")"), R"("available":false)");
    CHECK_HAS(nobody.edit("scenario-edit-0012", replacing("docs/X.md", now, "Prose.", "0")), R"("code":"not-offered")");
    CHECK_HAS(nobody.ask("review-1", R"("op":"list")"), R"("code":"not-offered")");

    // presence: who else is looking, by session; claims in the log count too; both end
    {
        // two sessions of one server: this one, and another
        const std::string mine = owner.session, myView = owner.view;
        owner.session = member(owner.host.handle(R"({"schema":"session-1","op":"open"})"), "session");
        owner.view = owner.open("worktree");
        const std::string theirs = owner.session, theirView = owner.view;
        const auto as = [&](bool other) {
            owner.session = other ? theirs : mine;
            owner.view = other ? theirView : myView;
        };
        as(false);
        CHECK_HAS(owner.ask("session-1", R"("op":"presence","path":"docs/X.md","from":3,"to":5,"ttl":600)"),
                  std::format(R"("expires":{})", clock + 30));
        CHECK_HAS(owner.ask("session-1", R"("op":"peers")"), R"("peers":[])");   // not oneself
        as(true);
        CHECK_HAS(owner.ask("session-1", R"("op":"peers","path":"docs/X.md")"),
                  std::format(R"("peers":[{{"actor":"person/owner","source":"presence","path":"docs/X.md","from":3,"to":5,"expires":{}}}])", clock + 30));
        CHECK_HAS(owner.ask("session-1", R"("op":"peers","path":"other.md")"), R"("peers":[])");
        as(false);
        CHECK_HAS(owner.ask("session-1", R"("op":"presence")"), R"("ok":true)");
        as(true);
        CHECK_HAS(owner.ask("session-1", R"("op":"peers")"), R"("peers":[])");
        CHECK_HAS(owner.ask("session-1", R"("op":"presence","path":"../x")"), R"("code":"bad-request","field":"path")");
        CHECK_HAS(owner.ask("session-1", R"("op":"presence","path":"docs/X.md","from":0,"to":5)"), R"("code":"bad-request","field":"from")");
        CHECK_HAS(nobody.ask("session-1", R"("op":"peers")"), R"("code":"not-offered")");

        auto document = app::GitRefDocument::open(repo.path(), {});
        CHECK(document.has_value());
        if (!document) return finish();
        const auto writer = document->writer("agent/b");
        auto events = document->replay();
        CHECK(writer.has_value() && events.has_value());
        if (!writer || !events) return finish();
        MemoryLog batch;
        StoreOptions options;
        options.writer = *writer;
        options.sink = &batch;
        (void)registerClaimReducers(options.registry);
        Store store(std::move(options));
        store.merge(std::move(*events));
        const auto taken = takeClaim(store, ClaimPolicy::standard(), *writer, ClaimRequest{TargetKind::file, "docs/X.md", {}, "write", 60}, clock);
        // beside it, a claim on an item everyone may see and one on an item the query hides
        for (const char* key : {"plain-item", "secret-item"}) {
            LayerItem item;
            item.key = key;
            item.kind = "note";
            item.title = key;
            CHECK(store.putItem("review", "agent/b", {item, {}, {}}).has_value());
        }
        CHECK(store.tag("secret-item", "private/b", "agent/b").has_value());
        for (const char* key : {"plain-item", "secret-item"})
            CHECK(takeClaim(store, ClaimPolicy::standard(), *writer, ClaimRequest{TargetKind::item, key, {}, "write", 60}, clock).has_value());
        CHECK(taken.has_value() && document->append(*writer, batch.events(), false).has_value());
        const std::string all = owner.ask("session-1", R"("op":"peers")");
        CHECK_HAS(all, "plain-item");
        CHECK(!all.contains("secret-item"));
        CHECK_HAS(owner.ask("session-1", R"("op":"peers","path":"docs/X.md")"),
                  std::format(R"({{"actor":"agent/b","source":"claim","kind":"file","target":"docs/X.md","path":"docs/X.md","mode":"write","expires":{}}})", clock + 60));
        // the server keeps what it has read: a log removed under it is read afresh, and what it held is gone with it
        std::vector<std::pair<std::string, std::string>> kept;   // every shared stream: ref and tip
        std::istringstream refs(repo.out(R"x(for-each-ref "--format=%(refname) %(objectname)" refs/sub0canvas/)x"));
        for (std::string ref, tip; refs >> ref >> tip;) kept.emplace_back(ref, tip);
        CHECK(!kept.empty());
        for (const auto& [ref, tip] : kept) CHECK(repo.git("update-ref -d " + ref));
        CHECK_HAS(owner.ask("session-1", R"("op":"peers","path":"docs/X.md")"), R"("peers":[])");
        // a log that cannot be read hides no session: they are listed, with why the claims are not
        const std::string blob = repo.out("hash-object -w docs/X.md");
        for (const auto& [ref, tip] : kept) CHECK(repo.git("update-ref " + ref + " " + blob));
        as(false);
        (void)owner.ask("session-1", R"("op":"presence","path":"docs/X.md")");
        as(true);
        const std::string partial = owner.ask("session-1", R"("op":"peers")");
        CHECK_HAS(partial, R"("claimsProblem":)");
        CHECK_HAS(partial, R"("source":"presence")");
        as(false);
        (void)owner.ask("session-1", R"("op":"presence")");
        as(true);
        for (const auto& [ref, tip] : kept) CHECK(repo.git("update-ref " + ref + " " + tip));
        CHECK_HAS(owner.ask("session-1", R"("op":"peers","path":"docs/X.md")"), R"("actor":"agent/b")");
        (void)owner.ask("session-1", R"("op":"presence","path":"docs/X.md")");
        clock += 61;
        as(false);
        CHECK_HAS(owner.ask("session-1", R"("op":"peers")"), R"("peers":[])");   // both have ended
        as(true);
        (void)owner.ask("session-1", R"("op":"presence","path":"docs/X.md")");
        CHECK_HAS(owner.ask("session-1", R"("op":"close")"), R"("ok":true)");
        as(false);
        CHECK_HAS(owner.ask("session-1", R"("op":"peers")"), R"("peers":[])");   // gone with its session
    }

    // under the editor: the file changes between the record and the write, or the process ends there
    {
        int names = 0;
        CommandGate gate({}, [&] { return "n" + std::to_string(++names); });
        app::DocumentEditor editor({repo.path(), "agent/a", {}, [&] { return clock; }});
        const auto run = [&](const std::string& requestId, const app::EditAsked& wanted) {
            const CommandAsked asked = editor.bound("s", requestId, "digest-" + requestId);
            const auto confirmation = editor.prepare(gate, asked);
            CHECK(confirmation.has_value());
            return editor.edit(gate, asked, confirmation ? confirmation->name : std::string{}, wanted);
        };
        const auto quote = [&](const std::string& from, const std::string& to) {
            return app::EditAsked{"docs/X.md", contentId(read(file)), {{TextChange::Kind::replaceText, 0, 0, from, to}}};
        };
        {   // a tree is written out only where nothing is, or where the same text already is
            const MemorySource::Files tree{{"a.txt", "a\n"}, {"sub/b.txt", "b\n"}};
            const MemorySource held(tree);
            const fs::path into = root / "out";
            const auto first = app::materialise(held, "worktree", {}, into);
            CHECK(first.has_value() && first->size() == 2);
            CHECK_EQ(read(into / "sub" / "b.txt"), std::string("b\n"));
            const auto again = app::materialise(held, "worktree", {}, into);
            CHECK(again.has_value() && again->empty());
            std::ofstream(into / "a.txt", std::ios::binary) << "mine\n";
            fs::remove(into / "sub" / "b.txt");
            CHECK(!app::materialise(held, "worktree", {}, into).has_value());
            CHECK(!fs::exists(into / "sub" / "b.txt"));
            fs::remove_all(into);
        }
        {   // a claim taken on the section, as `sub0canvas claim` and the MCP server take one, refuses the editor until it is released
            const std::string text = read(file);
            std::string section;
            const auto line = 1 + std::ranges::count(std::string_view(text).substr(0, text.find("Prose.")), '\n');
            for (const auto& scope : foldStructure("docs/X.md", text).scopes)   // preorder: the innermost holding the line comes last
                if (scope.kind == "heading" && scope.first <= line && line <= scope.last) section = scope.target;
            CHECK(!section.empty());
            const auto claim = [&](bool take) {
                auto book = app::ClaimBook::open(root, true);
                CHECK(book.has_value());
                if (!book) return;
                if (take) CHECK(book->take("docs/X.md", section, "agent/b", clock).has_value());
                else CHECK(book->release("docs/X.md", section, "agent/b", clock).has_value());
            };
            claim(true);
            const auto refused = run("claimed-edit-0000001", quote("Prose.", "Claimed."));
            CHECK(!refused.has_value() && refused.error().message.contains("claimed by agent/b"));
            CHECK_EQ(read(file), text);
            claim(false);
        }
        editor.beforeWrite([&] { std::ofstream(file, std::ios::binary) << "someone else's\n"; });
        const auto beaten = run("under-edit-00000001", quote("Prose.", "Verse."));
        CHECK(beaten.has_value() && !beaten->written);
        CHECK_EQ(read(file), std::string("someone else's\n"));
        // asked again, it still says that the file does not hold what it made
        editor.beforeWrite({});
        const auto retried = run("under-edit-00000001", quote("someone", "anyone"));
        CHECK(!retried.has_value() || (retried->replayed && !retried->written));

        std::ofstream(file, std::ios::binary) << kept;
        struct Ended {};
        editor.beforeWrite([] { throw Ended{}; });
        bool ended = false;
        try {
            (void)run("under-edit-00000002", quote("Prose.", "Verse."));
        } catch (const Ended&) {
            ended = true;
        }
        CHECK(ended);
        CHECK_EQ(read(file), kept);   // recorded, not written
        editor.beforeWrite({});
        // a journal that names a path outside the working tree is not acted on: nothing there is written or removed
        const fs::path journals = root / ".git" / "sub0canvas" / "pending", forged = journals / "forged.json";
        const fs::path beyond = root.parent_path() / "beyond.md.sub0canvas-0.tmp";
        std::ofstream(beyond, std::ios::binary) << "";
        std::string journal = read(fs::directory_iterator(journals)->path());
        const auto named = journal.find("docs/X.md");
        CHECK(named != std::string::npos);
        if (named != std::string::npos) journal.replace(named, 9, "../beyond.md");
        std::ofstream(forged, std::ios::binary) << journal;
        // another log's call leaves that journal to the log that recorded it
        app::DocumentEditor other({repo.path(), "agent/a", "other", [&] { return clock; }});
        const CommandAsked elsewhere = other.bound("s", "other-edit-00000001", "digest-other");
        const auto allowed = other.prepare(gate, elsewhere);
        CHECK(allowed.has_value());
        const auto refusedThere = other.edit(gate, elsewhere, allowed ? allowed->name : std::string{},
                                             app::EditAsked{"docs/X.md", contentId(kept), {{TextChange::Kind::replaceText, 0, 0, "absent", "x"}}});
        CHECK(!refusedThere.has_value());
        CHECK_EQ(read(file), kept);
        // what a process that ended mid-write leaves is removed; a file of someone's own with such a name stays
        std::ofstream(root / "docs" / "X.md.sub0canvas-0.tmp", std::ios::binary) << "";
        std::ofstream(root / "docs" / "X.md.sub0canvas-1.tmp", std::ios::binary) << "mine\n";
        const auto next = run("under-edit-00000003", app::EditAsked{"docs/X.md", contentId(kept), {{TextChange::Kind::replaceText, 0, 0, "Much more.", "Less."}}});
        CHECK(next.has_value());
        CHECK_HAS(read(file), "Verse.");   // the earlier write was made first
        CHECK_HAS(read(file), "Less.");
        CHECK(next.has_value() && next->recovered == std::vector<std::string>{"docs/X.md"});
        CHECK(!fs::exists(root / "docs" / "X.md.sub0canvas-0.tmp"));
        CHECK_EQ(read(root / "docs" / "X.md.sub0canvas-1.tmp"), std::string("mine\n"));
        CHECK(fs::exists(beyond) && fs::exists(forged));
        fs::remove(beyond);
        fs::remove(forged);
        CHECK(fs::is_empty(journals));

        // a file written since, even back to the old text, is not written over by a recorded edit
        const std::string before = read(file);
        editor.beforeWrite([] { throw Ended{}; });
        try {
            (void)run("under-edit-00000004", quote("Less.", "None."));
        } catch (const Ended&) {
        }
        editor.beforeWrite({});
        std::ofstream(file, std::ios::binary) << before;
        fs::last_write_time(file, fs::last_write_time(file) + std::chrono::seconds{2});
        const auto later = run("under-edit-00000005", app::EditAsked{"docs/X.md", contentId(before), {{TextChange::Kind::replaceText, 0, 0, "Verse.", "Ode."}}});
        CHECK(later.has_value() && later->recovered.empty());
        CHECK_HAS(read(file), "Less.");

        // An editor kept between requests reads only what is new: another's edits of the same file, a change on disk, and a log that no longer continues
        // what it read.
        app::DocumentEditor second({repo.path(), "agent/a", {}, [&] { return clock; }});
        const auto by = [&](app::DocumentEditor& who, const std::string& requestId, const std::string& base, const std::string& from, const std::string& to) {
            clock += 61;   // past the gate's rate window
            const CommandAsked asked = who.bound("s", requestId, "digest-" + requestId);
            const auto confirmation = who.prepare(gate, asked);
            CHECK(confirmation.has_value());
            return who.edit(gate, asked, confirmation ? confirmation->name : std::string{},
                            app::EditAsked{"docs/X.md", base, {{TextChange::Kind::replaceText, 0, 0, from, to}}});
        };
        std::ofstream(file, std::ios::binary) << "one\ntwo\nthree\nfour\nfive\n";
        const std::string start = contentId(read(file));
        CHECK(by(editor, "kept-edit-0000000001", start, "one", "ONE").has_value());
        CHECK(by(second, "kept-edit-0000000002", contentId(read(file)), "three", "THREE").has_value());
        // the first editor's next one is made against the text before both, and is carried over them
        const auto carried = by(editor, "kept-edit-0000000003", start, "five", "FIVE");
        CHECK(carried.has_value() && carried->written);
        CHECK_EQ(read(file), std::string("ONE\ntwo\nTHREE\nfour\nFIVE\n"));
        std::ofstream(file, std::ios::binary) << "ONE\nTWO outside\nTHREE\nfour\nFIVE\n";
        CHECK(by(second, "kept-edit-0000000004", contentId(read(file)), "four", "FOUR").has_value());
        CHECK(by(editor, "kept-edit-0000000005", contentId(read(file)), "TWO outside", "TWO").has_value());
        CHECK_EQ(read(file), std::string("ONE\nTWO\nTHREE\nFOUR\nFIVE\n"));
        CHECK(fs::remove_all(root / ".git" / "refs" / "sub0canvas-local") > 0);   // the private log is gone: nothing continues what was read
        const auto afresh = by(editor, "kept-edit-0000000006", contentId(read(file)), "FOUR", "4");
        CHECK(afresh.has_value() && afresh->written);
        CHECK_EQ(read(file), std::string("ONE\nTWO\nTHREE\n4\nFIVE\n"));

        // another writer's edit that sorts among those already read (it was made without seeing them): the log is read again, and carries over it
        const fs::path late = root / "docs" / "Late.md";
        const auto lateBy = [&](const std::string& requestId, const std::string& base, const std::string& from, const std::string& to) {
            clock += 61;
            const CommandAsked asked = editor.bound("s", requestId, "digest-" + requestId);
            const auto confirmation = editor.prepare(gate, asked);
            CHECK(confirmation.has_value());
            return editor.edit(gate, asked, confirmation ? confirmation->name : std::string{},
                               app::EditAsked{"docs/Late.md", base, {{TextChange::Kind::replaceText, 0, 0, from, to}}});
        };
        std::ofstream(late, std::ios::binary) << "a\nb\nc\n";
        CHECK(lateBy("late-edit-0000000001", contentId(read(late)), "a", "A").has_value());
        auto log = app::GitRefDocument::open(repo.path());
        CHECK(log.has_value());
        if (log) {
            const auto writer = log->writer("agent/c");
            const auto record = recordEdit("docs/Late.md", std::string("a\nb\nc\n"), "a\nb\nC\n", "agent/c", log->bodies());
            CHECK(writer.has_value() && record.has_value() && log->replay().has_value());
            Event event;
            event.kind = std::string(kCanvasEditKind);
            event.writer = *writer;
            event.lamport = 1;
            event.subject = "docs/Late.md";
            event.payload = canvasEditJson(*record);
            CHECK(log->append(*writer, {event}, true).has_value());
            const auto over = lateBy("late-edit-0000000002", contentId("a\nb\nC\n"), "b", "B");   // a text only that edit made
            CHECK(over.has_value() && over->written);
            CHECK_EQ(read(late), std::string("A\nB\nc\n"));
        }

        // a log not named in the options is the one HEAD commits to: it is followed when HEAD moves
        fs::create_directories(root / ".sub0canvas");
        std::ofstream(root / ".sub0canvas" / "config.json", std::ios::binary) << R"({"document":"moved"})";
        CHECK(repo.git("add .sub0canvas/config.json"));
        CHECK(repo.git("-c user.name=t -c user.email=t@example.test commit --quiet -m moved"));
        CHECK(!fs::exists(root / ".git" / "refs" / "sub0canvas-local" / "moved"));
        CHECK(lateBy("moved-edit-000000001", contentId(read(late)), "B", "b").has_value());
        CHECK(fs::exists(root / ".git" / "refs" / "sub0canvas-local" / "moved"));
    }
    return finish();
}
