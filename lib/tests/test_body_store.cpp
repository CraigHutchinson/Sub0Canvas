// CL2 (docs/sessions/capture-and-lifetime.md): a body is stored once and read back by its content id, in memory and in a directory. The expected id is git's own
// (`git hash-object`), written here by hand, not computed by the code under test.
#include "sub0platform/testing/check.hpp"
#include "file_body_store.hpp"
#include "sub0canvas/body_store.hpp"
#include "test_support.hpp"

#include <filesystem>
#include <fstream>
#include <string>

using namespace sub0canvas;
using sub0canvas::app::FileBodyStore;

namespace {

namespace fs = std::filesystem;

std::size_t filesUnder(const fs::path& dir)
{
    std::size_t n = 0;
    for (const auto& e : fs::recursive_directory_iterator(dir)) n += e.is_regular_file() ? 1 : 0;
    return n;
}

/// What every implementation promises.
void contract(BodyStore& store)
{
    const std::string hello = "hello\n", id = "ce013625030ba8dba906f756967f9e9ca394464a";
    CHECK(!store.get(id).has_value());
    const auto first = store.put(hello), second = store.put(hello);
    CHECK(first.has_value() && second.has_value());
    if (!first || !second) return;
    CHECK_EQ(*first, id);
    CHECK_EQ(*second, id);
    CHECK_EQ(store.get(id).value_or("?"), hello);
    const std::string binary("a\0b\r\n", 5);
    const auto other = store.put(binary);
    CHECK(other.has_value());
    if (other) CHECK(store.get(*other) == binary);   // bytes, not text: no newline translation
    const auto empty = store.put("");
    CHECK(empty.has_value());
    if (empty) CHECK(store.get(*empty) == std::string{});
    // Only a content id names a body.
    CHECK(!store.get("").has_value());
    CHECK(!store.get("../../x").has_value());
}

}  // namespace

int main()
{
    MemoryBodyStore memory;
    contract(memory);
    CHECK_EQ(memory.size(), std::size_t{3});

    const fs::path dir = fs::temp_directory_path() / "sub0canvas_test_body_store";
    std::error_code ec;
    fs::remove_all(dir, ec);
    {
        FileBodyStore files(dir);
        contract(files);
        CHECK_EQ(filesUnder(dir), std::size_t{3});   // one file a body, and no temporary left behind
    }
    {
        // Another store over the same directory reads them; a damaged body is not returned as if it were whole, and putting it again repairs it.
        FileBodyStore files(dir);
        const std::string id = "ce013625030ba8dba906f756967f9e9ca394464a";
        CHECK_EQ(files.get(id).value_or("?"), std::string("hello\n"));
        const fs::path file = dir / "ce" / id.substr(2);
        CHECK(fs::exists(file));
        std::ofstream(file, std::ios::binary | std::ios::trunc) << "hel";
        CHECK(!files.get(id).has_value());
        CHECK(files.put("hello\n").has_value());
        CHECK_EQ(files.get(id).value_or("?"), std::string("hello\n"));
    }
    fs::remove_all(dir, ec);
#ifndef _WIN32
    {   // a store that came with a link for a folder writes nothing through it
        const auto base = std::filesystem::temp_directory_path() / "sub0canvas_test_body_link";
        std::filesystem::remove_all(base);
        std::filesystem::create_directories(base / "outside");
        std::filesystem::create_directory_symlink(base / "outside", base / ".bodies");
        sub0canvas::app::FileBodyStore linked(base / ".bodies");
        CHECK(!linked.put("text").has_value());
        CHECK(std::filesystem::is_empty(base / "outside"));
        std::filesystem::remove_all(base);
    }
#endif
    return finish();
}
