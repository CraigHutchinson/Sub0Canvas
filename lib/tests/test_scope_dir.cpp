// CL3 over a directory: a scope is a directory under the root, one segment a writer; a dry run changes nothing, a removal leaves the parent's own events as
// they were and records what went, and a refused removal deletes and records nothing.
#include "sub0platform/testing/check.hpp"
#include "file_log.hpp"
#include "scope_dir.hpp"
#include "scope_archive.hpp"
#include <cstdint>
#include <fstream>
#include "sub0canvas/store.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <filesystem>
#include <string>

using namespace sub0canvas;
using sub0canvas::app::FileLog;
using sub0canvas::app::FileLogHeader;

namespace {

namespace fs = std::filesystem;
using testsupport::slurp;

Event put(const std::string& writer, std::uint64_t lamport, const std::string& key)
{
    Event e;
    e.kind = "item.put@1";
    e.writer = {"p", writer};
    e.lamport = lamport;
    e.subject = key;
    e.payload = R"({"layer":"issues","source":"s","kind":"error","title":"t","detail":""})";
    return e;
}

void write(const fs::path& root, const std::string& scope, const std::string& writer, const Event& e, const std::string& stated)
{
    FileLogHeader h{scope, {}, {}};
    h.scope = stated;
    auto log = FileLog::openScoped(root, scope, writer, h);
    CHECK(log.has_value());
    if (log) log->append(e);
}

}  // namespace

int main()
{
    const fs::path root = fs::temp_directory_path() / "sub0canvas_test_scope_dir";
    std::error_code ec;
    fs::remove_all(root, ec);
    write(root, "p/r1", "run", put("run", 1, "plan"), "p/r1");
    write(root, "p/r1/a1", "att", put("att", 2, "att/one"), "p/r1/a1");
    write(root, "p/r1/a1/deeper", "att2", put("att2", 3, "att/two"), "p/r1/a1/deeper");
    const fs::path parent = root / "p/r1/run.ndjson", attempt = root / "p/r1/a1/att.ndjson";
    const std::string parentBefore = slurp(parent), attemptBefore = slurp(attempt);

    {
        const auto unsealed = app::planRemoval(root, "p/r1/a1", 100);
        CHECK(unsealed.has_value() && !unsealed->allowed());
        CHECK(app::sealScope(root, "p/r1/a1").has_value());
        const auto dry = app::planRemoval(root, "p/r1/a1", 100);
        CHECK(dry.has_value());
        if (dry) {
            CHECK(dry->allowed());
            CHECK_EQ(dry->events, std::uint64_t{2});   // the nested scope goes with it
            CHECK_EQ(dry->segments.size(), std::size_t{2});
        }
        CHECK_EQ(slurp(parent), parentBefore);
        const auto sealed = slurp(attempt);
        CHECK_EQ(sealed.substr(sealed.find('\n')), attemptBefore.substr(attemptBefore.find('\n')));
    }
    {
        // Never a root, a name that leaves the root, or a directory holding what is not a segment of that scope.
        const WriterId self{"p", "clean"};
        CHECK(!app::removeScope(root, "p", "r", self, 100, "").has_value());
        CHECK(!app::removeScope(root, "p/r1/..", "r", self, 100, "").has_value());
        CHECK(!app::removeScope(root, "p/r1/none", "r", self, 100, "").has_value());
        fs::create_directories(root / "p/r1/odd");
        FileLogHeader wrong;
        wrong.scope = "p/r1/elsewhere";
        std::ofstream(root / "p/r1/odd/w.ndjson") << app::fileLogHeaderLine(wrong) << '\n';
        CHECK(!app::removeScope(root, "p/r1/odd", "r", self, 100, "").has_value());
        CHECK(fs::exists(root / "p/r1/odd/w.ndjson"));
        fs::remove_all(root / "p/r1/odd");
    }
    {
        // Refused: the parent links into it. Nothing recorded, nothing deleted.
        Event link = put("run", 5, "plan");
        link.kind = "item.link@1";
        link.payload = R"({"kind":"causes","key":"att/one"})";
        write(root, "p/r1", "run2", link, "p/r1");
        const auto refused = app::removeScope(root, "p/r1/a1", "r", {"p", "clean"}, 100, "");
        CHECK(refused.has_value());
        if (refused) CHECK(!refused->allowed());
        CHECK(fs::exists(attempt));
        CHECK(!fs::exists(root / "p/r1/clean.ndjson"));
        fs::remove(root / "p/r1/run2.ndjson");
    }
    {
        auto parentWriter = FileLog::openScoped(root, "p/r1", "run");
        CHECK(parentWriter.has_value());
        CHECK(!app::removeScope(root, "p/r1/a1", "attempt over", {"p", "clean"}, 100, "").has_value());
        CHECK(fs::exists(attempt));
        CHECK(!fs::exists(root / "p/r1/clean.ndjson"));
    }
    {
        const auto done = app::removeScope(root, "p/r1/a1", "attempt over", {"p", "clean"}, 100, "2026-12-02T00:00:00Z");
        CHECK(done.has_value());
        if (done) CHECK(done->allowed());
        CHECK(!fs::exists(root / "p/r1/a1"));
        CHECK(!FileLog::openScoped(root, "p/r1/a1/new-child", "new").has_value());
        CHECK(!FileLog::open(root / "p/r1/a1/unscoped.ndjson").has_value());
        CHECK(!FileLog::openScoped(root / "p/r1/a1", "nested", "new").has_value());
        CHECK(!fs::exists(root / "p/r1/a1"));
        CHECK_EQ(slurp(parent), parentBefore);
        const auto record = FileLog::read(root / "p/r1/clean.ndjson");
        CHECK(record.has_value());
        if (record) {
            CHECK_EQ(record->header().scope, std::string("p/r1"));
            const auto events = record->since(0);
            CHECK_EQ(events.size(), std::size_t{1});
            if (!events.empty()) {
                CHECK_EQ(events[0].kind, std::string("scope.removed@1"));
                CHECK_EQ(events[0].subject, std::string("p/r1/a1"));
                CHECK_EQ(events[0].lamport, std::uint64_t{4});   // after everything seen, the removed events included
            }
        }
    }
    {
        // An interruption after the parent record leaves the sealed files to be removed.
        // Resuming consumes that record instead of appending a second removal.
        write(root, "p/r1/a2", "retry", put("retry", 6, "retry/one"), "p/r1/a2");
        CHECK(app::sealScope(root, "p/r1/a2").has_value());
        {
            auto parentLog = FileLog::openScoped(root, "p/r1", "clean");
            CHECK(parentLog.has_value());
            if (parentLog) {
                Event record = put("clean", 7, "p/r1/a2");
                record.kind = "scope.removed@1";
                record.payload = R"({"reason":"interrupted","events":1,"bytes":1})";
                parentLog->append(record);
            }
        }
        CHECK(app::removeScope(root, "p/r1/a2", "retry", {"p", "clean"}, 100, "").has_value());
        CHECK(!fs::exists(root / "p/r1/a2"));
        const auto parentLog = FileLog::read(root / "p/r1/clean.ndjson");
        CHECK(parentLog.has_value() && parentLog->size() == 2);
    }
#ifndef _WIN32
    {   // a root that came with a link among its metadata writes nothing through it
        const fs::path linked = root.string() + "_linked", outside = root.string() + "_outside";
        fs::remove_all(linked, ec);
        write(linked, "p/r1", "run", put("run", 1, "plan"), "p/r1");
        std::ofstream(outside) << "mine\n";
        fs::create_directories(linked / ".canvas-scopes/sealing/p/r1");
        fs::create_symlink(outside, linked / ".canvas-scopes/sealing/p/r1/run.ndjson");
        CHECK(!app::sealScope(linked, "p/r1").has_value());
        CHECK_EQ(slurp(outside), std::string("mine\n"));
        fs::remove_all(linked, ec);
        fs::remove(outside, ec);
    }
#endif
    {
        // A hidden directory in the deletion tree is unexpected retained data.
        fs::create_directories(root / "p/r1/hidden/.notes");
        std::ofstream(root / "p/r1/hidden/.notes/keep") << "keep";
        CHECK(!app::sealScope(root, "p/r1/hidden").has_value());
        CHECK(fs::exists(root / "p/r1/hidden/.notes/keep"));
    }
    {
        auto first = FileLog::openScoped(root, "p/live", "lane1");
        auto second = FileLog::openScoped(root, "p/live", "lane2");
        CHECK(first && second);
        if (first && second) {
            app::LiveScopeEvents reader(root);
            const Event known = put("lane1", 10, "live/first");
            const Event late = put("lane2", 8, "live/late");
            first->append(known);
            const auto initial = reader.refresh();
            CHECK(initial && *initial && std::ranges::find(**initial, known) != (**initial).end());
            const auto unchanged = reader.refresh();
            CHECK(unchanged && !*unchanged);
            second->append(late);
            const auto advanced = reader.refresh();
            CHECK(advanced && *advanced && std::ranges::find(**advanced, known) != (**advanced).end());
            CHECK(advanced && *advanced && std::ranges::find(**advanced, late) != (**advanced).end());
        }
    }
    {   // scope segments reject trailing dots and Windows reserved device names
        for (const char* bad : {"p/a.", "p/con", "p/PRN", "p/aux.txt", "p/nul", "p/COM1", "p/lpt9.x", "p/com0"})
            CHECK(!app::validScopeName(bad));
        for (const char* ok : {"p/console", "p/com10", "p/a.b", "p/r1_2-3"})
            CHECK(app::validScopeName(ok));
    }
    fs::remove_all(root, ec);
    return finish();
}
