// `sub0canvas review` as built (docs/AGENT_REVIEW.md section 7), run as a process on a temporary repository: exit codes, which store each command writes and by
// how many commits, what a read leaves alone, the held lock and the anchor rule. What the operations answer is test_review_commands' to check.
#include "sub0platform/testing/check.hpp"
#include "git_ref_document.hpp"
#include "git_source.hpp"
#include "sub0canvas/revision_index.hpp"
#include "temp_repo.hpp"
#include "test_support.hpp"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

#ifndef _WIN32
#include <sys/wait.h>
#endif

using namespace sub0canvas;
namespace fs = std::filesystem;

namespace {

using testsupport::slurp;

struct Ran
{
    int code = -1;
    std::string out, err;
};

void put(const fs::path& file, const std::string& text) { std::ofstream(file, std::ios::binary) << text; }

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

struct Cli
{
    std::string exe, repo;
    fs::path scratch;

    [[nodiscard]] Ran operator()(const std::string& args, const std::string& stdinText = {}) const
    {
        const fs::path in = scratch / "stdin.txt", out = scratch / "stdout.txt", err = scratch / "stderr.txt";
        put(in, stdinText);
        std::string command = "\"" + exe + "\" review " + args + " --repo \"" + repo + "\" <\"" + in.string() + "\" >\"" + out.string() + "\" 2>\"" + err.string() + "\"";
#ifdef _WIN32
        command = "\"" + command + "\"";   // cmd.exe takes the outer pair off
#endif
        int status = std::system(command.c_str());
#ifndef _WIN32
        status = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
        return {status, slurp(out), slurp(err)};
    }
};

/// Sets, or with an empty value removes, a variable of this process, which the commands it starts inherit.
void setEnvironment(const char* name, const std::string& value)
{
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    if (value.empty()) unsetenv(name);
    else setenv(name, value.c_str(), 1);
#endif
}

/// The commits of every ref under `prefix`, one writer a ref.
int commits(const testsupport::TempRepo& repo, const std::string& prefix)
{
    const std::string count = repo.out("rev-list --count --glob=" + prefix + "/*");
    return count.empty() ? 0 : std::stoi(count);
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc != 3) return 2;
    const fs::path root = fs::absolute(argv[1]);
    fs::create_directories(root);
    const testsupport::TempRepo repo(root / "work");
    CHECK(repo.git("config core.autocrlf false"));
    const Cli cli{fs::absolute(argv[2]).string(), repo.path(), root};
    put(fs::path(repo.path()) / "calc.txt", "one\ntwo\nthree\n");
    CHECK(repo.git("add calc.txt"));
    CHECK(repo.git("-c user.name=t -c user.email=t@example.test commit --quiet -m one"));
    const auto shared = [&] { return commits(repo, "refs/sub0canvas/main"); };
    const auto local = [&] { return commits(repo, "refs/sub0canvas-local/main"); };

    {   // reading writes nothing, not even the clone's id
        CHECK_EQ(cli("list --as agent/a").code, 0);
        CHECK_EQ(repo.out("for-each-ref refs/sub0canvas refs/sub0canvas-local"), std::string{});
        CHECK_EQ(repo.out("config --local --default none --get sub0canvas.cloneId"), std::string("none"));
    }
    {   // help, and a request that cannot be made: exit 2, nothing written
        const Ran help = cli("--help");
        CHECK_EQ(help.code, 0);
        CHECK(contains(help.out, "usage: sub0canvas review"));
        CHECK_EQ(cli("comment --body x").code, 2);                       // no --as
        CHECK_EQ(cli("comment --as agent/a --body x --nope y").code, 2);   // unknown option
        const Ran bad = cli("state --as agent/a --key nope --state done");
        CHECK_EQ(bad.code, 2);
        CHECK(contains(bad.out, R"("ok":false)") && contains(bad.out, R"("field":"reason")"));
        const Ran mangled = cli("acknowledge --as agent/a --sub s --frontier {oops");
        CHECK_EQ(mangled.code, 2);
        CHECK(contains(mangled.err, "--frontier is not a JSON object"));
        CHECK_EQ(shared() + local(), 0);
    }
    {   // an anchor names a committed line: a changed file is refused, and so are a missing file and line
        const Ran made = cli("comment --as person/owner --body look --anchor calc.txt:2");
        CHECK_EQ(made.code, 0);
        CHECK(contains(made.out, R"("ok":true)"));
        CHECK_EQ(shared(), 1);
        CHECK_EQ(cli("comment --as person/owner --body look --anchor calc.txt:9").code, 2);
        CHECK_EQ(cli("comment --as person/owner --body look --anchor none.txt:1").code, 2);
        put(fs::path(repo.path()) / "calc.txt", "one\nTWO\nthree\n");
        const Ran dirty = cli("comment --as person/owner --body again --anchor calc.txt:2");
        CHECK_EQ(dirty.code, 2);
        CHECK(contains(dirty.err, "uncommitted"));
        CHECK_EQ(shared(), 1);
    }
    {   // one commit per command per store: a subscription is the reader's own (private), a reply is shared
        CHECK_EQ(cli("subscribe --as agent/a --sub s").code, 0);
        CHECK_EQ(shared(), 1);
        CHECK_EQ(local(), 1);
        const Ran inbox = cli("inbox --as agent/a --sub s");
        CHECK_EQ(inbox.code, 0);
        CHECK_EQ(shared() + local(), 2);
        const std::size_t frontier = inbox.out.find(R"("frontier":)");
        CHECK(frontier != std::string::npos);
        if (frontier != std::string::npos) {
            put(root / "frontier.json", inbox.out.substr(frontier + 11, inbox.out.rfind('}') - frontier - 11));
            CHECK_EQ(cli("acknowledge --as agent/a --sub s --frontier-file \"" + (root / "frontier.json").string() + "\"").code, 0);
            CHECK_EQ(local(), 2);
            CHECK(contains(cli("inbox --as agent/a --sub s").out, R"("counts":{"items":0,)"));
        }
        CHECK_EQ(cli("comment --as agent/a --body private --local").code, 0);
        CHECK_EQ(shared(), 1);
        CHECK_EQ(local(), 3);
    }
    {   // a reply to a private comment stays private without --local: it repeats the comment's title and anchor
        const testsupport::TempRepo quiet(root / "quiet");
        const Cli in{cli.exe, quiet.path(), root};
        CHECK_EQ(in("comment --as agent/a --body hush --key p1 --local").code, 0);
        CHECK_EQ(in("reply --as agent/b --to p1 --body answer --key r1").code, 0);
        CHECK_EQ(in("reply --as agent/c --to r1 --body more").code, 0);
        CHECK_EQ(quiet.out("for-each-ref refs/sub0canvas"), std::string{});
        CHECK_EQ(commits(quiet, "refs/sub0canvas-local/main"), 3);
        // The same from a document held open, which does not read back what it appended.
        auto document = app::GitRefDocument::open(quiet.path());
        CHECK(document.has_value());
        if (document) {
            const WriterId writer{"c-held", "agent/a"};
            const auto event = [&](const char* kind, std::uint64_t lamport, const char* subject, const char* payload) {
                return Event{kind, writer, lamport, subject, "2026-12-23T00:00:00Z", payload, {}};
            };
            const auto asked = document->append(writer, {event("item.put@1", 10, "p2", "{}")}, true);
            CHECK(asked.has_value() && !*asked);   // private because it was asked for: nothing to tell
            const auto reply = document->append(writer, {event("item.put@1", 11, "r2", "{}"), event("item.link@1", 12, "r2", R"({"kind":"repliesTo","key":"p2"})")}, false);
            CHECK(reply.has_value() && *reply);   // held back without being asked: the caller is told
            CHECK_EQ(quiet.out("for-each-ref refs/sub0canvas"), std::string{});
        }
    }
    {   // --stdin: one response a line, and the worst exit code of them
        const Ran two = cli("--stdin --as agent/b", "{\"op\":\"comment\",\"body\":\"from stdin\"}\n{\"op\":\"nothing\"}\n");
        CHECK_EQ(two.code, 2);
        CHECK(contains(two.out, R"("op":"comment")") && contains(two.out, R"("ok":false)"));
        CHECK_EQ(shared(), 2);
    }
    {   // run from a git hook, which exports GIT_DIR: --repo still says which repository is written
        const testsupport::TempRepo other(root / "other");
        setEnvironment("GIT_DIR", (fs::path(other.path()) / ".git").string());
        CHECK_EQ(cli("comment --as agent/hook --body hooked").code, 0);
        setEnvironment("GIT_DIR", {});
        CHECK_EQ(shared(), 3);
        CHECK_EQ(other.out("for-each-ref"), std::string{});
        CHECK_EQ(other.out("config --local --default none --get sub0canvas.cloneId"), std::string("none"));
    }
    {   // another process holds the writer's lock: exit 1, the message names the lock, nothing is written; another writer is not held up
        auto document = app::GitRefDocument::open(repo.path());
        CHECK(document.has_value());
        if (document) {
            const auto held = document->lock("agent/a");
            CHECK(held.has_value());
            const Ran blocked = cli("comment --as agent/a --body waiting");
            CHECK_EQ(blocked.code, 1);
            CHECK(contains(blocked.err, ".agent%2Fa.lock") || contains(blocked.err, ".lock"));
            CHECK_EQ(cli("comment --as agent/c --body free").code, 0);
            CHECK_EQ(shared(), 4);
        }
    }
    {   // inbox --wait: its own write leaves it waiting (124 at the timeout), another actor's write wakes it (0)
        CHECK_EQ(cli("subscribe --as agent/w --sub w --from now").code, 0);
        CHECK_EQ(cli("comment --as agent/w --body mine").code, 0);
        const Ran quiet = cli("inbox --as agent/w --sub w --wait --timeout 1");
        CHECK_EQ(quiet.code, 124);
        CHECK(contains(quiet.out, R"("counts":{"items":0,)"));
        const Cli second{cli.exe, cli.repo, root / "waiter"};
        fs::create_directories(second.scratch);
        Ran woken;
        std::thread waiter([&] { woken = second("inbox --as agent/w --sub w --wait --timeout 60"); });
        std::this_thread::sleep_for(std::chrono::seconds(2));
        CHECK_EQ(cli("comment --as agent/x --body news").code, 0);
        waiter.join();
        CHECK_EQ(woken.code, 0);
        CHECK(contains(woken.out, R"("counts":{"items":1,)"));
        CHECK_EQ(cli("inbox --as agent/w --sub none --wait --timeout 60").code, 2);   // a bad request does not wait
        CHECK_EQ(cli("list --as agent/w --wait").code, 2);
        CHECK_EQ(cli("inbox --as agent/w --sub w --timeout 1").code, 2);
    }
    {   // a command-line anchor carries the block the revision index gives that line at HEAD, so a `blocks` subscription is delivered the comment
        put(fs::path(repo.path()) / "calc.cpp", "int add(int a, int b)\n{\n    return a + b;\n}\n\nint sub(int a, int b)\n{\n    return a - b;\n}\n");
        CHECK(repo.git("add calc.cpp"));
        CHECK(repo.git("-c user.name=t -c user.email=t@example.test commit --quiet -m two"));
        const app::GitSource source(repo.path());
        RevisionIndex index(source);
        const auto head = source.resolve("HEAD");
        CHECK(head.has_value());
        const auto sub = head ? index.named({"calc.cpp"}, *head, "sub") : decltype(index.named({}, "", ""))({});
        CHECK(sub && sub->size() == 1);
        if (sub && sub->size() == 1) {
            const std::string subscribe = R"({"op":"subscribe","sub":"k","from":"now","query":{"blocks":[")" + sub->front() + R"("]}})";
            CHECK_EQ(cli("--stdin --as agent/k", subscribe + "\n").code, 0);
            CHECK_EQ(cli("comment --as person/owner --body elsewhere --anchor calc.cpp:3").code, 0);
            CHECK(contains(cli("inbox --as agent/k --sub k").out, R"("counts":{"items":0,)"));
            CHECK_EQ(cli("comment --as person/owner --body here --anchor calc.cpp:8").code, 0);
            CHECK(contains(cli("inbox --as agent/k --sub k").out, R"("counts":{"items":1,)"));
        }
    }
    {   // inbox and list report an anchored line where it is now, and say when its text is gone
        put(fs::path(repo.path()) / "calc.cpp", "// sums\n// and differences\nint add(int a, int b)\n{\n    return a + b;\n}\n\nint sub(int a, int b)\n{\n    return a - b;\n}\n");
        CHECK(repo.git("add calc.cpp"));
        CHECK(repo.git("-c user.name=t -c user.email=t@example.test commit --quiet -m three"));
        const std::string moved = cli("inbox --as agent/k --sub k").out;
        CHECK(contains(moved, R"("at":"calc.cpp:10")"));
        CHECK(contains(moved, R"("outcome":"resolved")") && contains(moved, R"("reason":"shifted")"));
        CHECK(contains(moved, "at calc.cpp:10: here"));
        // an uncommitted edit is what the reader has open: the anchor is placed in it
        put(fs::path(repo.path()) / "calc.cpp", "// not committed\n// sums\n// and differences\nint add(int a, int b)\n{\n    return a + b;\n}\n\nint sub(int a, int b)\n{\n    return a - b;\n}\n");
        CHECK(contains(cli("list --as agent/k").out, R"("at":"calc.cpp:11")"));
        CHECK(repo.git("checkout --quiet -- calc.cpp"));
        CHECK(repo.git("rm --quiet calc.cpp"));
        CHECK(repo.git("-c user.name=t -c user.email=t@example.test commit --quiet -m gone"));
        const std::string gone = cli("list --as agent/k").out;
        CHECK(contains(gone, "at calc.cpp:8 (text gone): here"));
        CHECK(contains(gone, R"("reason":"fileGone")"));
    }
    return finish();
}
