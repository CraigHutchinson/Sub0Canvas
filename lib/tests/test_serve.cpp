// What `sub0canvas serve` answers, line by line (app/serve_host.hpp): sessions own views, `query-1` reads through a view, `fold` renders a supplied
// text, and every refusal is an answer in the caller's schema.
#include "serve_loop.hpp"
#include "sub0platform/testing/check.hpp"
#include "temp_repo.hpp"

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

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

/// What the workers write, line by line, with a way to wait for a given answer.
class Answers : public std::streambuf
{
public:
    [[nodiscard]] bool wait(const std::string& part)
    {
        std::unique_lock lock(mutex_);
        return written_.wait_for(lock, std::chrono::seconds(10), [&] { return all_.find(part) != all_.npos; });
    }
    [[nodiscard]] std::vector<std::string> lines()
    {
        const std::scoped_lock lock(mutex_);
        std::vector<std::string> out;
        std::istringstream in(all_);
        for (std::string line; std::getline(in, line);) out.push_back(line);
        return out;
    }

protected:
    int overflow(int c) override
    {
        const std::scoped_lock lock(mutex_);
        if (c != traits_type::eof()) all_.push_back(static_cast<char>(c));
        written_.notify_all();
        return traits_type::not_eof(c);
    }

private:
    std::mutex mutex_;
    std::condition_variable written_;
    std::string all_;
};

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

    // lanes: what may run beside what
    CHECK(host.laneOf(R"({"schema":"session-1","op":"fold"})").empty());
    CHECK(host.laneOf(R"({"schema":"query-1","op":"tree","view":"v9"})") == "view v9");
    CHECK(host.laneOf(R"({"schema":"session-1","op":"edit","view":"v9"})") == "host");
    CHECK(host.laneOf(R"({"schema":"review-1","op":"list","view":"v9"})") == "host");
    CHECK(host.laneOf("not json") == "host");
    CHECK(host.laneOf(std::string(host.maxRequestBytes() + 1, ' ')).empty());

    // without workers, one answer a request, in order
    {
        std::istringstream in("not json\n{\"schema\":\"session-1\",\"op\":\"open\"}\n");
        std::ostringstream out;
        io::serveLoop(in, out, watching);
        CHECK_HAS(out.str(), R"({"schema":"session-1","ok":true,"op":"open","session":"s1")");
        CHECK(out.str().starts_with("{"));
    }

    // with workers: a request that is held up holds its own lane only. The `presence` below waits inside the host's clock until the question that follows
    // it has been answered, which one thread could never do.
    {
        Answers answers;
        std::ostream out(&answers);
        bool overtaken = false;
        io::ServeHost busy({.repos = {{"self", repo.path()}}, .actor = "person/t", .clock = [&] {
            overtaken = answers.wait(R"("id":"q1")");
            return Instant{1000};
        }});
        CHECK(member(busy.handle(R"({"schema":"session-1","op":"open"})"), "session") == "s1");
        CHECK_HAS(busy.handle(R"({"schema":"session-1","op":"view.open","session":"s1","repo":"self"})"), R"("view":"v1")");
        CHECK_HAS(busy.handle(R"({"schema":"session-1","op":"view.open","session":"s1","repo":"self"})"), R"("view":"v2")");
        std::string requests = R"({"schema":"session-1","op":"presence","id":"slow","session":"s1","view":"v1","path":"a.cpp"})" "\n";
        for (int i = 1; i <= 100; ++i) {
            requests += std::format(R"({{"schema":"query-1","op":"tree","id":"q{}","session":"s1","view":"v1"}})", i) + '\n';
            requests += std::format(R"({{"schema":"session-1","op":"fold","id":"f{}","request":{{"path":"a.cpp","text":"int beta() {{\n    return {};\n}}\n","level":"signatures"}}}})", i, i % 7) + '\n';
            requests += std::format(R"({{"schema":"query-1","op":"blocks","id":"b{}","path":"a.cpp","session":"s1","view":"v2"}})", i) + '\n';
        }
        requests += R"({"schema":"session-1","op":"commands","id":"after","session":"s1"})" "\n";
        std::istringstream in(requests);
        io::serveLoop(in, out, busy, 4);
        CHECK(overtaken);

        std::map<int, std::size_t> at;   // request number to the position of its answer
        const auto lines = answers.lines();
        for (std::size_t i = 0; i < lines.size(); ++i) at[std::stoi(lines[i])] = i;
        CHECK(lines.size() == 302 && at.size() == 302 && at.begin()->first == 1 && at.rbegin()->first == 302);
        for (int i = 5; i <= 299; i += 3) CHECK(at[i - 3] < at[i] && at[i - 1] < at[i + 2]);   // each view's questions, in the order asked
        CHECK(at[1] < at[302]);                                       // and the host's
        for (int i = 1; i <= 100; ++i) {
            const std::string& line = lines[at[3 * i - 1]];
            CHECK(line.starts_with(std::to_string(3 * i - 1) + " {"));
            CHECK_HAS(line, std::format(R"("id":"q{}")", i));
            CHECK_HAS(lines[at[3 * i]], R"("ok":true,"op":"fold")");
            CHECK_HAS(lines[at[3 * i + 1]], R"("ok":true,"op":"blocks")");
        }
    }

    return finish();
}
