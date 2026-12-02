// CL3 over a directory: a scope is a directory under the root, one segment a writer; a dry run changes nothing, a removal leaves the parent's own events as
// they were and records what went, and a refused removal deletes and records nothing.
#include "sub0platform/testing/check.hpp"
#include "file_log.hpp"
#include "scope_dir.hpp"
#include "sub0canvas/store.hpp"
#include "test_support.hpp"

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
    auto log = FileLog::open(root / scope / (writer + ".ndjson"), h);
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
        const auto dry = app::planRemoval(root, "p/r1/a1", 100);
        CHECK(dry.has_value());
        if (dry) {
            CHECK(dry->allowed());
            CHECK_EQ(dry->events, std::uint64_t{2});   // the nested scope goes with it
            CHECK_EQ(dry->segments.size(), std::size_t{2});
        }
        CHECK_EQ(slurp(parent), parentBefore);
        CHECK_EQ(slurp(attempt), attemptBefore);
    }
    {
        // Never a root, a name that leaves the root, or a directory holding what is not a segment of that scope.
        const WriterId self{"p", "clean"};
        CHECK(!app::removeScope(root, "p", "r", self, 100, "").has_value());
        CHECK(!app::removeScope(root, "p/r1/..", "r", self, 100, "").has_value());
        CHECK(!app::removeScope(root, "p/r1/none", "r", self, 100, "").has_value());
        write(root, "p/r1/odd", "w", put("w", 4, "odd"), "p/r1/elsewhere");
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
        const auto done = app::removeScope(root, "p/r1/a1", "attempt over", {"p", "clean"}, 100, "2026-12-02T00:00:00Z");
        CHECK(done.has_value());
        if (done) CHECK(done->allowed());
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
    fs::remove_all(root, ec);
    return finish();
}
