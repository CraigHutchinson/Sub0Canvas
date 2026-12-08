// CL5 (docs/sessions/capture-and-lifetime.md): a sealed scope is copied into a directory that reads back the same, with the parent's events on its subjects
// and the bodies asked for. Nothing live is removed; an archive that is not whole is not accepted.
#include "sub0platform/testing/check.hpp"
#include "file_body_store.hpp"
#include "file_log.hpp"
#include "scope_archive.hpp"
#include "source_placement.hpp"
#include "sub0canvas/content_id.hpp"
#include "sub0canvas/store.hpp"
#include "test_support.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace sub0canvas;
using sub0canvas::app::FileLog;
using sub0canvas::app::FileLogHeader;

namespace {

namespace fs = std::filesystem;
using testsupport::slurp;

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

void write(const fs::path& root, const std::string& scope, const std::string& writer, const std::vector<Event>& events)
{
    FileLogHeader h{scope, {}, {}};
    h.scope = scope;
    auto log = FileLog::openScoped(root, scope, writer, h);
    CHECK(log.has_value());
    if (log)
        for (const Event& e : events) log->append(e);
}

std::string snapshot(const std::vector<Event>& events)
{
    Store s;
    s.merge(events);
    return s.snapshotJson();
}

}  // namespace

int main()
{
    {
        constexpr auto bundle = R"json([
            {"path":"work/layers/turn-10.json","text":"{\"schema\":\"layered-doc-1\",\"turn\":10,\"files\":{\"a\":{\"revision\":2,\"revisionId\":\"r2\",\"textId\":\"eb5a316cbd195d26e3f768c7dd8e1b47299e17f8\"}},\"blocks\":[]}"},
            {"path":"work/layers/turn-2.json","text":"{\"schema\":\"layered-doc-1\",\"turn\":2,\"files\":{\"a\":{\"revision\":1,\"revisionId\":\"r1\",\"textId\":\"eb5a316cbd195d26e3f768c7dd8e1b47299e17f8\"}},\"blocks\":[],\"texts\":{\"eb5a316cbd195d26e3f768c7dd8e1b47299e17f8\":\"target\\n\"}}"}
        ])json";
        const auto source = app::sourceSnapshot(bundle);
        CHECK(source.has_value());
        if (!source) return finish();
        app::PublishedAnchorResolver resolver(*source, "work");
        DocumentAnchor anchor;
        anchor.document = "foreign";
        anchor.source = {.path = "a", .revision = "old", .quote = "target", .prefix = {}, .suffix = {}, .blockId = {}, .textId = {}};
        for (int i = 0; i < 2048; ++i) {
            const auto placement = resolver.place(anchor);
            CHECK(placement && placement->outcome == Outcome::moved && placement->line == 1 && !placement->editable);
            if (!placement) break;
        }
        CHECK(!resolver.place(anchor));
    }
    const fs::path dir = fs::temp_directory_path() / "sub0canvas_test_scope_archive";
    std::error_code ec;
    fs::remove_all(dir, ec);
    const fs::path root = dir / "live", archive = dir / "r1-archive";
    const Event one = put("run", 2, "run/one"), two = put("att", 3, "att/two"), onRun = ev("top", 4, "item.tag@1", "run/one", R"({"tag":"kept"})"),
                unrelated = put("top", 1, "top/other");
    write(root, "p", "top", {unrelated, onRun});
    write(root, "p/r1", "run", {one});
    write(root, "p/r1/a1", "att", {two});
    app::FileBodyStore bodies(root / ".bodies");
    const auto body = bodies.put("a captured reply\n");
    CHECK(body.has_value());
    if (!body) return finish();
    const std::vector<std::string> wanted{*body};

    {
        auto live = FileLog::openScoped(root, "p/r1/a1", "att");
        CHECK(live.has_value());
        CHECK(!FileLog::openScoped(root, "p/r1/a1", "att").has_value());
        CHECK(!app::sealScope(root, "p/r1").has_value());
        const auto unchanged = FileLog::read(root / "p/r1/run.ndjson");
        CHECK(unchanged.has_value() && !unchanged->header().sealed);
    }

    // An unsealed segment is refused, and nothing is left behind.
    CHECK(!app::archiveScope(root, "p/r1", archive, wanted, bodies).has_value());
    CHECK(!fs::exists(archive));

    {
        // Sealing keeps every event line byte for byte; a sealed segment is not appended to; sealing again changes nothing.
        const std::string before = slurp(root / "p/r1/run.ndjson");
        const auto sealed = app::sealScope(root, "p/r1");
        CHECK(sealed.has_value());
        if (sealed) CHECK_EQ(*sealed, std::size_t{2});
        const std::string after = slurp(root / "p/r1/run.ndjson");
        CHECK_EQ(after.substr(after.find('\n')), before.substr(before.find('\n')));
        CHECK(!FileLog::openScoped(root, "p/r1", "run").has_value());
        CHECK(!FileLog::openScoped(root, "p/r1/new-child", "new").has_value());
        CHECK(!fs::exists(root / "p/r1/new-child"));
        const auto again = app::sealScope(root, "p/r1");
        CHECK(again.has_value() && *again == 0);
        CHECK_EQ(slurp(root / "p/r1/run.ndjson"), after);
    }

    // An archive under the live root would be scanned again as live segments.
    CHECK(!app::archiveScope(root, "p/r1", root / "archives" / "r1", wanted, bodies).has_value());
    CHECK(!fs::exists(root / "archives"));

    // A body that is not held refuses the archive.
    const std::vector<std::string> missing{std::string(40, '0')};
    CHECK(!app::archiveScope(root, "p/r1", archive, missing, bodies).has_value());
    CHECK(!fs::exists(archive));

    {
        // A leftover temporary from an interrupted run is not an archive and does not stop the next one.
        fs::create_directories(dir / "r1-archive.tmp");
        std::ofstream(dir / "r1-archive.tmp" / "junk") << "x";
        CHECK(!app::readArchive(dir / "r1-archive.tmp").has_value());
        const auto done = app::archiveScope(root, "p/r1", archive, wanted, bodies);
        CHECK(done.has_value());
        CHECK_EQ(slurp(dir / "r1-archive.tmp" / "junk"), std::string("x"));
        const auto back = app::readArchive(archive);
        CHECK(back.has_value());
        if (back) {
            CHECK_EQ(back->size(), std::size_t{3});   // the scope's two and the parent's one on its subject, not the unrelated one
            CHECK_EQ(snapshot(*back), snapshot({one, two, onRun}));
        }
        CHECK(app::FileBodyStore(archive / ".bodies").get(*body).has_value());
        CHECK(bodies.get(*body).has_value());          // copied, not moved
        CHECK(fs::exists(root / "p/r1/a1/att.ndjson"));
        CHECK(!app::archiveScope(root, "p/r1", archive, wanted, bodies).has_value());   // never over an existing one
    }
    {
        const fs::path manifest = archive / "manifest.json";
        const std::string original = slurp(manifest);
        auto replaceManifest = [&](std::string_view text) {
            std::ofstream(manifest, std::ios::binary | std::ios::trunc) << text;
        };
        replaceManifest(R"({"schema":"canvas-archive-1","scope":"p/r1"})");
        CHECK(!app::readArchive(archive).has_value());
        replaceManifest(R"({"schema":"canvas-archive-1","scope":"p/r1","files":[]})");
        CHECK(!app::readArchive(archive).has_value());

        replaceManifest(original + " trailing text");
        CHECK(!app::readArchive(archive).has_value());
        replaceManifest(R"({"scope":"p/r2",)" + original.substr(1));
        CHECK(!app::readArchive(archive).has_value());

        const std::size_t first = original.find("[{") + 1, last = original.find('}', first);
        replaceManifest(original.substr(0, first) + original.substr(first, last - first + 1) + "," + original.substr(first));
        CHECK(!app::readArchive(archive).has_value());

        std::string wrongScope = original;
        wrongScope.replace(wrongScope.find(R"("scope":"p/r1")"), std::string_view(R"("scope":"p/r1")").size(), R"("scope":"p/r2")");
        replaceManifest(wrongScope);
        CHECK(!app::readArchive(archive).has_value());
        replaceManifest(original);

        const auto segment = archive / "p/r1/run.ndjson";
        const std::string sealed = slurp(segment);
        std::string unsealed = sealed;
        unsealed.replace(unsealed.find(R"("sealed":true)"), std::string_view(R"("sealed":true)").size(), R"("sealed":false)");
        for (const auto& invalid : {unsealed, sealed + "torn"}) {
            std::ofstream(segment, std::ios::binary | std::ios::trunc) << invalid;
            std::string updated = original;
            const std::size_t entry = updated.find(R"("path":"p/r1/run.ndjson")");
            updated.replace(updated.find(contentId(sealed), entry), contentId(sealed).size(), contentId(invalid));
            const std::size_t size = updated.find(R"("size":)", entry) + std::string_view(R"("size":)").size();
            updated.replace(size, std::to_string(sealed.size()).size(), std::to_string(invalid.size()));
            replaceManifest(updated);
            CHECK(!app::readArchive(archive).has_value());
        }
        std::ofstream(segment, std::ios::binary | std::ios::trunc) << sealed;
        replaceManifest(original);
        std::ofstream(archive / "extra.txt") << "unexpected";
        CHECK(!app::readArchive(archive).has_value());
        fs::remove(archive / "extra.txt");

        fs::copy_file(segment, dir / "outside.ndjson");
        fs::remove(segment);
        fs::create_symlink(dir / "outside.ndjson", segment, ec);
        if (!ec) CHECK(!app::readArchive(archive).has_value());
        fs::remove(segment);
        fs::rename(dir / "outside.ndjson", segment);
        CHECK(app::readArchive(archive).has_value());
    }
    {
        // A damaged archive is not read as whole.
        std::ofstream(archive / "p/r1/run.ndjson", std::ios::binary | std::ios::app) << "x";
        CHECK(!app::readArchive(archive).has_value());
    }
    fs::remove_all(dir, ec);
    return finish();
}
