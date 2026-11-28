// Separate-process receiving proof for history --blocks-native. Emits a projection for comparison by the Git test.
#include "sub0canvas/native_block_table.hpp"
#include "json_util.hpp"

#include <array>
#include <cstdio>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

int main()
{
#ifdef _WIN32
    if (_setmode(_fileno(stdin), _O_BINARY) == -1) return 2;
#endif
    std::vector<std::byte> bytes;
    std::array<std::byte, 16 * 1024> chunk{};
    for (;;) {
        const auto n = std::fread(chunk.data(), 1, chunk.size(), stdin);
        if (n > sub0protocol::maxFrameBytes - bytes.size()) return 2;
        const auto piece = std::span{chunk}.first(n);
        bytes.insert(bytes.end(), piece.begin(), piece.end());
        if (n < chunk.size()) break;
    }
    if (std::ferror(stdin)) return 2;
    const auto table = sub0canvas::readNativeBlockTable(bytes);
    if (!table) {
        const auto message = sub0protocol::describe(table.error());
        std::fprintf(stderr, "%.*s\n", static_cast<int>(message.size()), message.data());
        return 2;
    }

    sub0canvas::json::Writer out;
    out.beginObject().kv("requested", table->requestedRevision()).kv("indexed", table->indexedRevision())
        .kv("ordinal", table->ordinal()).kvBool("historyCut", table->historyCut()).key("unknown").beginArray();
    for (std::size_t i = 0; i < table->unknownCount(); ++i) {
        const auto [revision, path] = *table->unknown(i);
        out.beginObject().kv("revision", revision).kv("path", path).endObject();
    }
    out.endArray().key("blocks").beginArray();
    for (std::size_t i = 0; i < table->blockCount(); ++i) {
        const auto block = *table->block(i);
        out.beginObject().kv("id", block.id).kv("path", block.path).kv("name", block.name).kv("signature", block.signature)
            .kv("first", block.first).kv("last", block.last).endObject();
    }
    out.endArray().endObject();
    const auto json = out.take();
    return std::fwrite(json.data(), 1, json.size(), stdout) == json.size() && std::fflush(stdout) == 0 ? 0 : 2;
}
