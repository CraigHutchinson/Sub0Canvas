// JSONL adapter for the read-only Git browse API.
#include "browse_session.hpp"
#include "projection.hpp"

#include <iostream>

namespace sub0canvas::app {
namespace {

std::string failure(std::string_view reason)
{
    json::Writer out;
    out.beginObject().kvBool("ok", false).kv("error", reason).endObject();
    return out.take();
}

std::string_view errorName(io::BrowseError error)
{
    switch (error) {
    case io::BrowseError::openUnavailable: return "repository, revision or selected Git backend unavailable";
    case io::BrowseError::invalidPath: return "invalid operation or path";
    case io::BrowseError::folderUnavailable: return "folder unavailable";
    case io::BrowseError::cursorPastFolder: return "cursor past folder";
    }
    return {};
}

std::string_view statusName(io::BrowseFileStatus status)
{
    switch (status) {
    case io::BrowseFileStatus::text: return "text";
    case io::BrowseFileStatus::binary: return "binary";
    case io::BrowseFileStatus::oversized: return "oversized";
    case io::BrowseFileStatus::unavailable: return "unavailable";
    }
    return {};
}

std::string request(io::BrowseSession& session, simdjson::dom::parser& parser, std::string_view wire)
{
    if (wire.size() > 4096) return failure("request too large");
    const simdjson::padded_string input(wire);
    simdjson::dom::element message;
    if (parser.parse(input).get(message) != simdjson::SUCCESS) return failure("invalid request");
    std::string_view op, path;
    if (message["op"].get_string().get(op) != simdjson::SUCCESS || message["path"].get_string().get(path) != simdjson::SUCCESS
        || !io::BrowseSession::validPath(path)) return failure("invalid operation or path");

    json::Writer out;
    out.beginObject().kvBool("ok", true);
    if (op == "stats") {
        const auto stats = session.stats();
        out.kv("gitCommands", static_cast<std::int64_t>(stats.gitCommands)).kv("oidReads", static_cast<std::int64_t>(stats.oidReads))
            .kv("pathReads", static_cast<std::int64_t>(stats.pathReads)).kv("entriesListed", static_cast<std::int64_t>(stats.entriesListed));
    } else if (op == "file" && !path.empty()) {
        const auto file = session.file(path);
        if (!file) return failure(errorName(file.error()));
        out.kv("path", file->path).kv("bytes", static_cast<std::int64_t>(file->bytes)).kv("status", statusName(file->status));
        if (file->status == io::BrowseFileStatus::text) {
            out.kv("text", file->text).key("blocks").beginArray();
            for (const auto& block : file->blocks)
                projection::writeBlock(out, Block{block.id, file->path, block.name, block.signature, block.first, block.last});
            out.endArray();
            if (!file->support.empty()) out.kv("language", file->language).kv("support", file->support);
        }
    } else if (op == "tree") {
        std::uint64_t cursor = 0;
        if (message["cursor"].get_uint64().get(cursor) != simdjson::SUCCESS) return failure("invalid cursor");
        const auto page = session.tree(path, cursor);
        if (!page) return failure(errorName(page.error()));
        out.key("entries").beginArray();
        for (const auto& entry : page->entries)
            out.beginObject().kv("name", entry.name).kvBool("folder", entry.folder).endObject();
        out.endArray().key("next");
        if (page->next) out.num(static_cast<std::int64_t>(*page->next));
        else out.null();
    } else {
        return failure("unknown operation");
    }
    return out.endObject().take();
}

}  // namespace

int browseCommand(int argc, char** argv)
{
    if (argc != 5) return 2;
    const std::string_view mode = argv[4];
    if (mode != "cli" && mode != "libgit2") return 2;
    auto session = io::BrowseSession::open(argv[2], argv[3], mode == "libgit2" ? GitAccess::libgit2 : GitAccess::cli);
    if (!session) {
        std::cout << failure(errorName(session.error())) << '\n' << std::flush;
        return 2;
    }
    json::Writer ready;
    ready.beginObject().kvBool("ok", true).kv("revision", session->revision()).kv("backend", mode).endObject();
    std::cout << ready.take() << '\n' << std::flush;
    simdjson::dom::parser parser;
    for (std::string line; std::getline(std::cin, line);) std::cout << request(*session, parser, line) << '\n' << std::flush;
    return 0;
}

}  // namespace sub0canvas::app
