// What `sub0canvas serve` answers, line by line (app/serve_host.hpp): sessions own views, `query-1` reads through a view, `fold` renders a supplied
// text, and every refusal is an answer in the caller's schema.
#include "serve_host.hpp"
#include "sub0platform/testing/check.hpp"
#include "temp_repo.hpp"

#include <filesystem>
#include <format>
#include <fstream>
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

}  // namespace

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    const fs::path root = fs::absolute(argv[1]);
    const testsupport::TempRepo repo(root);
    CHECK(repo.git("config core.autocrlf false"));
    std::ofstream(root / "a.cpp", std::ios::binary) << "int alpha() {\n    return 1;\n}\n";
    CHECK(repo.git("add -A"));
    CHECK(repo.git("-c user.name=t -c user.email=t@example.test commit --quiet -m one"));
    const std::string head = repo.out("rev-parse HEAD");

    io::ServeHost host({.repos = {{"self", repo.path()}}, .maxSessions = 2, .maxViews = 2});
    const auto ask = [&](const std::string& line) { return host.handle(line); };
    const auto openSession = [&] { return member(ask(R"({"schema":"session-1","op":"open"})"), "session"); };
    const auto openView = [&](const std::string& session) {
        return member(ask(std::format(R"({{"schema":"session-1","op":"view.open","session":"{}","repo":"self"}})", session)), "view");
    };
    const auto tree = [&](const std::string& session, const std::string& view) {
        return ask(std::format(R"({{"schema":"query-1","op":"tree","session":"{}","view":"{}"}})", session, view));
    };

    // a session, a view pinned at the commit, a read through it
    const std::string opened = ask(R"({"schema":"session-1","op":"open","id":7})");
    CHECK_HAS(opened, R"({"schema":"session-1","ok":true,"op":"open","id":7,"session":"s1","repos":["self"])");
    const std::string view = ask(R"({"schema":"session-1","op":"view.open","session":"s1","repo":"self","pin":"HEAD"})");
    CHECK_HAS(view, std::format(R"("at":{{"revisionId":"{}"}},"view":"v1","info":{{"schema":"query-1","ok":true,"op":"info")", head));
    CHECK_HAS(view, R"("backend":"cli")");
    const std::string listed = ask(R"({"schema":"query-1","op":"tree","id":"t","session":"s1","view":"v1"})");
    CHECK_HAS(listed, R"({"schema":"query-1","ok":true,"op":"tree","id":"t")");
    CHECK_HAS(listed, R"("name":"a.cpp")");
    CHECK(listed.find("unknownFields") == listed.npos);
    CHECK_HAS(ask(R"({"schema":"query-1","op":"file","path":"a.cpp","session":"s1","view":"v1"})"), R"("text":"int alpha() {\n    return 1;\n}\n")");

    // another session cannot read it; an unknown one is not found either
    const std::string other = openSession();
    CHECK(other == "s2");
    CHECK_HAS(tree(other, "v1"), R"({"schema":"query-1","ok":false,"op":"tree","error":{"code":"not-found","field":"view")");
    CHECK_HAS(tree("s9", "v1"), R"("code":"not-found","field":"session")");

    // what a view cannot be opened on
    CHECK_HAS(ask(R"({"schema":"session-1","op":"view.open","session":"s1","repo":"elsewhere"})"), R"("code":"not-found","field":"repo")");
    CHECK_HAS(ask(R"({"schema":"session-1","op":"view.open","session":"s1","repo":"self","pin":"no-such"})"), R"("code":"not-available","field":"pin")");
    {   // the working tree is a pin like any other
        io::ServeHost live({.repos = {{"self", repo.path()}}});
        (void)live.handle(R"({"schema":"session-1","op":"open"})");
        CHECK_HAS(live.handle(R"({"schema":"session-1","op":"view.open","session":"s1","repo":"self","pin":"worktree"})"),
                  std::format(R"("at":{{"revisionId":"{}","worktree":true}},"view":"v1")", head));
        // a file too large to show is named by its size and time and never read, in a listing or when asked for
        const std::size_t large = io::BrowseSession::kMaxFileBytes + 1;
        std::ofstream(root / "large.log", std::ios::binary) << std::string(large, 'x');
        const std::string unread = std::format("unread-{}-", large);
        CHECK_HAS(live.handle(R"({"schema":"query-1","op":"tree","session":"s1","view":"v1"})"), unread);
        const std::string answered = live.handle(R"({"schema":"query-1","op":"file","path":"large.log","session":"s1","view":"v1"})");
        CHECK_HAS(answered, "oversized");
        CHECK_HAS(answered, unread);
        fs::remove(root / "large.log");
    }
    {   // a line past the bound is kept only far enough to be refused, and the next one is read
        std::istringstream input("short\n" + std::string(100, 'x') + "\nlast");
        std::string line;
        CHECK(io::readRequestLine(input, line, 8) && line == "short");
        CHECK(io::readRequestLine(input, line, 8) && line == std::string(9, 'x'));
        CHECK(io::readRequestLine(input, line, 8) && line == "last");
        CHECK(!io::readRequestLine(input, line, 8));
    }
    CHECK_HAS(ask(R"({"schema":"session-1","op":"view.open","session":"s1","repo":"self","backend":"other"})"), R"("code":"bad-request","field":"backend")");

    // the view used least recently makes room, then the session used least recently
    const std::string second = openView("s1"), third = openView("s1");
    CHECK(second == "v2" && third == "v3");
    CHECK_HAS(tree("s1", "v1"), R"("field":"view")");
    CHECK_HAS(tree("s1", "v2"), R"("ok":true)");
    CHECK(openSession() == "s3");   // s2 was used before s1
    CHECK_HAS(tree("s2", "v2"), R"("field":"session")");
    CHECK_HAS(tree("s1", "v2"), R"("ok":true)");

    // closing
    CHECK_HAS(ask(R"({"schema":"session-1","op":"view.close","session":"s1","view":"v2"})"), R"({"schema":"session-1","ok":true,"op":"view.close"})");
    CHECK_HAS(tree("s1", "v2"), R"("field":"view")");
    CHECK_HAS(ask(R"({"schema":"session-1","op":"close","session":"s1"})"), R"("ok":true)");
    CHECK_HAS(tree("s1", "v3"), R"("field":"session")");

    // folding needs no session
    const std::string folded = ask(R"({"schema":"session-1","op":"fold","request":{"path":"a.cpp","text":"int alpha() {\n    return 1;\n}\n","level":"signatures"}})");
    CHECK_HAS(folded, R"({"schema":"session-1","ok":true,"op":"fold","result":{"path":"a.cpp","rendered":)");
    CHECK_HAS(ask(R"({"schema":"session-1","op":"fold","request":{"path":"a.cpp"}})"), R"("code":"bad-request","field":"request")");
    CHECK_HAS(ask(R"({"schema":"session-1","op":"fold"})"), R"("code":"bad-request","field":"request")");

    // refusals of the envelope
    CHECK_HAS(ask("{}"), R"("code":"bad-request","field":"schema")");
    CHECK_HAS(ask(R"({"schema":"other-1"})"), R"("code":"unsupported-schema")");
    CHECK_HAS(ask("not json"), R"("code":"bad-request")");
    CHECK_HAS(ask(R"({"schema":"session-1"})"), R"("code":"bad-request","field":"op")");
    CHECK_HAS(ask(R"({"schema":"session-1","op":"nope","id":1})"), R"({"schema":"session-1","ok":false,"op":"nope","id":1,"error":{"code":"unknown-op")");
    CHECK_HAS(ask(std::string(host.maxRequestBytes() + 1, ' ')), R"("code":"too-large")");

    // the event sources: none, one that cannot be read, and two to choose between
    const auto events = [](io::ServeHost& server, const std::string& members) {
        return server.handle(std::format(R"({{"schema":"canvas-event-provider-1","op":"manifest","id":"m"{}}})", members));
    };
    CHECK_HAS(events(host, ""), R"({"schema":"canvas-event-provider-1","ok":false,"op":"manifest","id":"m","error":{"code":"not-available","field":"source")");
    CHECK_HAS(events(host, R"(,"source":"other")"), R"("code":"bad-request","field":"source")");
    const fs::path live = root / "events";
    fs::create_directories(live / ".canvas-scopes");   // what makes a directory a managed scope root
    io::ServeHost watching({.live = {.root = live}});
    CHECK_HAS(events(watching, ""), R"("schema":"canvas-event-provider-1","op":"manifest","ok":true)");
    CHECK_HAS(events(watching, R"(,"source":"live")"), R"("ok":true)");
    CHECK_HAS(events(watching, R"(,"source":"archive")"), R"("code":"not-available","field":"source")");
    CHECK_HAS(events(watching, R"(,"other":1)"), R"("code":"unknown-field","field":"other")");
    io::ServeHost both({.archive = root / "no-archive", .live = {.root = live}});
    CHECK_HAS(events(both, ""), R"("code":"bad-request","field":"source")");
    CHECK_HAS(events(both, R"(,"source":"archive")"), R"("code":"not-available","field":"source")");
    CHECK_HAS(events(both, R"(,"source":"live")"), R"("ok":true)");

    return finish();
}
