// Read-only revision-pinned Git session. One bounded reply per JSON line on stdin.
#include "git_source.hpp"
#include "projection.hpp"

#include <algorithm>
#include <iostream>
#include <list>

namespace sub0canvas::app {
namespace {

constexpr std::size_t kPage = 128;
constexpr std::size_t kMaxText = 256 * 1024;

void reply(json::Writer& out)
{
    std::cout << out.take() << '\n' << std::flush;
}

bool validPath(std::string_view path)
{
    if (path.size() > 1024 || path.starts_with('/') || path.ends_with('/') || path.find_first_of("\\\r\n") != path.npos
        || path.contains('\0')) return false;
    while (!path.empty()) {
        const auto separator = path.find('/');
        const auto segment = path.substr(0, separator);
        if (segment.empty() || segment == "." || segment == "..") return false;
        if (separator == path.npos) break;
        path.remove_prefix(separator + 1);
    }
    return true;
}

std::string failure(std::string_view reason)
{
    json::Writer out;
    out.beginObject().kvBool("ok", false).kv("error", reason).endObject();
    return out.take();
}

class BrowseSession
{
public:
    BrowseSession(const GitSource& source, std::string revision) : source_(source), revision_(std::move(revision)) {}

    std::string request(std::string_view wire)
    {
        if (wire.size() > 4096) return failure("request too large");
        const simdjson::padded_string input(wire);
        simdjson::dom::element message;
        if (parser_.parse(input).get(message) != simdjson::SUCCESS) return failure("invalid request");
        std::string_view op, path;
        if (message["op"].get_string().get(op) != simdjson::SUCCESS || message["path"].get_string().get(path) != simdjson::SUCCESS
            || !validPath(path)) return failure("invalid operation or path");
        if (op == "stats") {
            json::Writer out;
            out.beginObject().kvBool("ok", true).kv("gitCommands", static_cast<std::int64_t>(source_.commands().size()))
                .kv("oidReads", static_cast<std::int64_t>(oidReads_)).kv("pathReads", static_cast<std::int64_t>(pathReads_)).endObject();
            return out.take();
        }
        if (op == "file" && !path.empty()) return file(std::string(path));
        if (op != "tree") return failure("unknown operation");
        std::uint64_t cursor = 0;
        if (message["cursor"].get_uint64().get(cursor) != simdjson::SUCCESS) return failure("invalid cursor");
        return tree(std::string(path), cursor);
    }

private:
    using Folder = std::pair<std::string, std::vector<GitEntry>>;

    const std::vector<GitEntry>* cachedFolder(std::string_view path)
    {
        const auto it = std::ranges::find(folders_, path, &Folder::first);
        if (it == folders_.end()) return nullptr;
        folders_.splice(folders_.begin(), folders_, it);
        return &folders_.front().second;
    }

    std::string tree(const std::string& path, std::uint64_t cursor)
    {
        const auto* entries = cachedFolder(path);
        if (!entries) {
            auto found = source_.children(revision_, path);
            if (!found) return failure("folder unavailable");
            folders_.emplace_front(path, std::move(*found));
            if (folders_.size() > 32) folders_.pop_back();
            entries = &folders_.front().second;
        }
        if (cursor > entries->size()) return failure("cursor past folder");
        const auto start = static_cast<std::size_t>(cursor);
        const auto end = start + std::min(kPage, entries->size() - start);
        json::Writer out;
        out.beginObject().kvBool("ok", true).key("entries").beginArray();
        for (std::size_t i = start; i < end; ++i)
            out.beginObject().kv("name", (*entries)[i].name).kvBool("folder", (*entries)[i].folder).endObject();
        out.endArray().key("next");
        if (end < entries->size()) out.num(static_cast<std::int64_t>(end));
        else out.null();
        out.endObject();
        return out.take();
    }

    std::string file(const std::string& path)
    {
        const auto slash = path.rfind('/');
        const std::string_view folder = slash == path.npos ? std::string_view{} : std::string_view(path).substr(0, slash);
        const std::string_view name = slash == path.npos ? std::string_view(path) : std::string_view(path).substr(slash + 1);
        FileText text;
        if (const auto* entries = cachedFolder(folder)) {
            const auto entry = std::ranges::lower_bound(*entries, name, {}, &GitEntry::name);
            if (entry != entries->end() && entry->name == name && !entry->folder) {
                ++oidReads_;
                text = source_.blob(entry->oid);
            }
        } else {
            ++pathReads_;
            auto batch = source_.read({{revision_, path}});
            text = std::move(batch.front());
        }
        json::Writer out;
        out.beginObject().kvBool("ok", true).kv("path", path).key("bytes").num(static_cast<std::int64_t>(text.text.size()));
        if (text.presence != Presence::present) {
            out.kv("status", "unavailable");
        } else if (text.text.size() > kMaxText) {
            out.kv("status", "oversized");
        } else if (text.text.contains('\0') || !simdjson::validate_utf8(text.text)) {
            out.kv("status", "binary");
        } else {
            BlockIndex index;
            index.update(path, text.text);
            out.kv("status", "text").kv("text", text.text).key("blocks").beginArray();
            for (const Block* block : index.blocks(path)) projection::writeBlock(out, *block);
            out.endArray();
        }
        out.endObject();
        return out.take();
    }

    const GitSource& source_;
    std::string revision_;
    std::list<Folder> folders_;
    std::size_t oidReads_ = 0, pathReads_ = 0;
    simdjson::dom::parser parser_;
};

}  // namespace

int browseCommand(int argc, char** argv)
{
    if (argc != 5) return 2;
    const std::string_view mode = argv[4];
    if (mode != "cli" && mode != "libgit2") return 2;
    const GitSource source(argv[2], mode == "libgit2" ? GitAccess::libgit2 : GitAccess::cli);
    const auto revision = source.resolve(argv[3]);
    if (!revision || (mode == "libgit2" && !source.hasNativeAccess())) {
        std::cout << failure("repository, revision or selected Git backend unavailable") << '\n' << std::flush;
        return 2;
    }
    json::Writer ready;
    ready.beginObject().kvBool("ok", true).kv("revision", *revision).kv("backend", mode).endObject();
    reply(ready);
    BrowseSession session(source, *revision);
    for (std::string line; std::getline(std::cin, line);) std::cout << session.request(line) << '\n' << std::flush;
    return 0;
}

}  // namespace sub0canvas::app
