// `query-1` over a pinned Git revision (docs/QUERY.md section 10). The vectors are written from the contract: the repository is made here, so every name, id,
// line and byte count is known before the source is asked.
#include "browse_query.hpp"
#include "sub0canvas/content_id.hpp"
#include "sub0platform/testing/check.hpp"
#include "temp_repo.hpp"

#include <filesystem>
#include <format>
#include <fstream>
#include <string>

using namespace sub0canvas;
namespace fs = std::filesystem;

namespace {

bool has(const std::string& answer, const std::string& part) { return answer.find(part) != std::string::npos; }

#define CHECK_HAS(answer, part)                                                                                                   \
    do {                                                                                                                          \
        const std::string _a = (answer), _p = (part);                                                                             \
        if (!has(_a, _p)) { std::fprintf(stderr, "%s:%d: missing %s\n in %s\n", __FILE__, __LINE__, _p.c_str(), _a.c_str()); ++gFailures; } \
    } while (0)

}  // namespace

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    const fs::path root = fs::absolute(argv[1]);
    const testsupport::TempRepo repo(root);
    CHECK(repo.git("config core.autocrlf false"));
    const auto put = [&](const std::string& path, const std::string& text) {
        fs::create_directories((root / path).parent_path());
        std::ofstream(root / path, std::ios::binary) << text;
    };
    const std::string code = "int alpha() {\n    return 1;\n}\n";
    put("a.cpp", code);
    put("bin.dat", std::string("a\0b", 3));
    put("big.txt", std::string(io::BrowseSession::kMaxFileBytes + 1, 'x'));
    put("utf.txt", "caf\xc3\xa9\n");
    put("sub/b.txt", "b\n");
    put("zed/c.txt", "c\n");
    CHECK(repo.git("add -A"));
    CHECK(repo.git("-c user.name=t -c user.email=t@example.test commit --quiet -m one"));
    const std::string head = repo.out("rev-parse HEAD");
    const std::string codeId = contentId(code);

    auto session = io::BrowseSession::open(repo.path(), "HEAD");
    CHECK(session.has_value());
    if (!session) return finish();
    io::BrowseQuery query(std::move(*session), "cli");
    const std::string at = std::format(R"("at":{{"revisionId":"{}"}})", head);

    {   // the hello and `info`
        const std::string hello = query.hello();
        CHECK_HAS(hello, R"({"schema":"query-1","ok":true,"op":"info",)" + at);
        CHECK_HAS(hello, R"("ops":["info","tree","file","blocks"])");
        CHECK_HAS(hello, R"("backend":"cli")");
        CHECK_HAS(query.handle(R"({"op":"info","id":7})"), R"("op":"info","id":7,)");
    }
    {   // a content id may not be read before this session has listed it
        CHECK_HAS(query.handle(std::format(R"({{"op":"file","textId":"{}"}})", codeId)), R"("code":"not-found","field":"textId")");
    }
    {   // folders by name, then files by name, paged by the last name sent
        const std::string first = query.handle(R"({"op":"tree","limit":3})");
        CHECK_HAS(first, R"({"name":"sub","kind":"folder"},{"name":"zed","kind":"folder"},{"name":"a.cpp","kind":"file","textId":")" + codeId +
                             R"(","revisionId":")" + head + R"("}],"next":"f:a.cpp")");
        CHECK(!has(first, "filesBelow"));
        const std::string rest = query.handle(R"({"op":"tree","cursor":"f:a.cpp"})");
        CHECK_HAS(rest, R"({"name":"big.txt","kind":"file")");
        CHECK(!has(rest, R"("name":"a.cpp")") && !has(rest, R"("kind":"folder")"));
        CHECK_HAS(rest, R"("next":null)");
        CHECK_HAS(query.handle(R"({"op":"tree","limit":1})"), R"("next":"d:sub")");
        CHECK_HAS(query.handle(R"({"op":"tree","cursor":"d:sub","limit":1})"), R"({"name":"zed","kind":"folder"}],"next":"d:zed")");
        CHECK_HAS(query.handle(R"({"op":"tree","path":"sub"})"), R"({"name":"b.txt","kind":"file")");
        CHECK_HAS(query.handle(R"({"op":"tree","path":"a.cpp"})"), R"("code":"not-a-folder")");
        CHECK_HAS(query.handle(R"({"op":"tree","path":"none"})"), R"("code":"not-found")");
        CHECK_HAS(query.handle(R"({"op":"tree","cursor":"7"})"), R"("code":"bad-cursor")");
    }
    {   // a file by path and by its listed id, in chunks that never split a character; a held text is not sent again
        const std::string byPath = query.handle(R"({"op":"file","path":"a.cpp"})");
        CHECK_HAS(byPath, std::format(R"("path":"a.cpp","revisionId":"{}","textId":"{}","bytes":{},"offset":0,"length":{})", head, codeId, code.size(), code.size()));
        CHECK_HAS(byPath, R"("text":"int alpha() {\n    return 1;\n}\n","next":null)");
        CHECK_HAS(query.handle(std::format(R"({{"op":"file","textId":"{}"}})", codeId)), R"("text":"int alpha()");
        const std::string held = query.handle(std::format(R"({{"op":"file","path":"a.cpp","have":["{}"]}})", codeId));
        CHECK_HAS(held, R"("have":true)");
        CHECK(!has(held, "\"text\":"));
        CHECK_HAS(query.handle(R"({"op":"file","path":"utf.txt","maxBytes":4})"), R"("length":3,"text":"caf","next":3)");
        CHECK_HAS(query.handle(R"({"op":"file","path":"utf.txt","offset":4})"), R"("code":"bad-request","field":"offset")");
        CHECK_HAS(query.handle(R"({"op":"file","path":"bin.dat"})"), R"("bytes":3,"binary":true})");
        CHECK_HAS(query.handle(R"({"op":"file","path":"big.txt"})"), std::format(R"("bytes":{},"oversized":true}})", io::BrowseSession::kMaxFileBytes + 1));
    }
    {   // blocks carry the copyable reference at the pinned commit
        const std::string blocks = query.handle(R"({"op":"blocks","path":"a.cpp"})");
        CHECK_HAS(blocks, std::format(R"("path":"a.cpp","textId":"{}","total":1)", codeId));
        CHECK_HAS(blocks, R"("path":"a.cpp","name":"alpha","signature":)");
        CHECK_HAS(blocks, R"("first":1,"last":3,"reference":")");
        CHECK_HAS(blocks, head.substr(0, 7));
        CHECK_HAS(query.handle(R"({"op":"blocks","path":"bin.dat"})"), R"("total":0,"binary":true)");
    }
    {   // refusals, each structured
        CHECK_HAS(query.handle(R"({"op":"file","path":"a.cpp","revision":1})"), R"("code":"bad-request","field":"revision")");
        CHECK_HAS(query.handle(R"({"op":"file","path":"../x"})"), R"("code":"bad-request","field":"path")");
        CHECK_HAS(query.handle(R"({"op":"file","path":"none.cpp"})"), R"("code":"not-found")");
        CHECK_HAS(query.handle(R"({"op":"file","path":"a.cpp/below"})"), R"("code":"not-found")");
        CHECK_HAS(query.handle(R"({"op":"events"})"), R"("code":"not-available")");
        CHECK_HAS(query.handle(R"({"op":"nonsense"})"), R"("code":"unknown-op")");
        CHECK_HAS(query.handle(R"({"schema":"query-2","op":"info"})"), R"("code":"unsupported-schema")");
        CHECK_HAS(query.handle("{"), R"("code":"bad-request")");
        CHECK_HAS(query.handle(R"({"op":"tree","colour":1})"), R"("unknownFields":["colour"])");
    }
    {   // one read serves `file` then `blocks`
        auto again = io::BrowseSession::open(repo.path(), head);
        CHECK(again.has_value());
        if (again) {
            io::BrowseQuery fresh(std::move(*again), "cli");
            (void)fresh.handle(R"({"op":"file","path":"a.cpp"})");
            (void)fresh.handle(R"({"op":"blocks","path":"a.cpp"})");
            CHECK_HAS(fresh.handle(R"({"op":"info"})"), R"("oidReads":1,"pathReads":0)");
        }
    }
    return finish();
}
