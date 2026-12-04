#include "scope_archive.hpp"

#include "file_body_store.hpp"
#include "file_log.hpp"
#include "json_util.hpp"
#include "scope_dir.hpp"
#include "sub0canvas/content_id.hpp"
#include "sub0canvas/scope_removal.hpp"

#include <format>
#include <fstream>
#include <iterator>
#include <set>
#include <system_error>

namespace sub0canvas::app {

namespace {

namespace fs = std::filesystem;

constexpr std::string_view kSchema = "canvas-archive-1";
constexpr const char* kManifest = "manifest.json";

std::expected<std::string, std::string> bytesOf(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::unexpected(std::format("cannot read {}", file.string()));
    return std::string{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::expected<void, std::string> writeBytes(const fs::path& file, std::string_view bytes)
{
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.flush();
    if (!out) return std::unexpected(std::format("cannot write {}", file.string()));
    return {};
}

std::expected<void, std::string> writeManifest(const fs::path& dir, std::string_view scope)
{
    json::Writer w;
    w.beginObject().kv("schema", kSchema).kv("scope", scope).key("files").beginArray();
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file()) continue;
        const auto bytes = bytesOf(it->path());
        if (!bytes) return std::unexpected(bytes.error());
        w.beginObject().kv("path", it->path().lexically_relative(dir).generic_string()).kv("id", contentId(*bytes))
            .kv("size", static_cast<std::int64_t>(bytes->size())).endObject();
    }
    if (ec) return std::unexpected(std::format("cannot list {}: {}", dir.string(), ec.message()));
    w.endArray().endObject();
    return writeBytes(dir / kManifest, w.take());
}

std::expected<void, std::string> build(const fs::path& root, const ScopeContents& read, std::string_view scope, const fs::path& into,
                                       std::span<const std::string> bodies, const BodyStore& source)
{
    std::set<std::string> subjects;
    for (const ScopeSegment& s : read.segments) {
        const auto bytes = bytesOf(root / s.name);
        if (!bytes) return std::unexpected(bytes.error());
        if (auto ok = writeBytes(into / s.name, *bytes); !ok) return ok;
        for (const Event& e : s.events) subjects.insert(e.subject);
    }
    FileLogHeader header;
    header.document = parentScope(scope);
    header.scope = header.document;
    header.sealed = true;
    std::string parent = fileLogHeaderLine(header) + "\n";
    for (const Event& e : read.others)
        if (subjects.contains(e.subject)) parent += eventJson(e) + "\n";
    if (auto ok = writeBytes(into / "parent.ndjson", parent); !ok) return ok;
    FileBodyStore archived(into / ".bodies");
    for (const std::string& id : bodies) {
        const auto body = source.get(id);
        if (!body) return std::unexpected(std::format("body {} is not held", id));
        if (auto put = archived.put(*body); !put) return std::unexpected(put.error());
    }
    return writeManifest(into, scope);
}

}  // namespace

std::expected<std::size_t, std::string> sealScope(const fs::path& root, std::string_view scope)
{
    auto access = ScopeAccess::lock(root);
    if (!access) return std::unexpected(access.error());
    auto held = access->holdWriters(scope);
    if (!held) return std::unexpected(held.error());
    auto read = readScope(root, scope);
    if (!read) return std::unexpected(read.error());
    if (auto ok = access->close(scope); !ok) return std::unexpected(ok.error());
    std::size_t sealed = 0;
    for (const ScopeSegment& s : read->segments) {
        if (s.sealed) continue;
        const fs::path file = root / s.name;
        auto log = FileLog::read(file);
        if (!log) return std::unexpected(log.error());
        const auto bytes = bytesOf(file);
        if (!bytes) return std::unexpected(bytes.error());
        FileLogHeader header = log->header();
        header.sealed = true;
        const std::size_t first = bytes->find('\n'), last = bytes->rfind('\n');   // a read log has a whole header line
        const std::string whole = fileLogHeaderLine(header) + bytes->substr(first, last - first + 1);
        const auto temporary = root / kScopeMetadata / "sealing" / s.name;
        if (auto ok = writeBytes(temporary, whole); !ok) return std::unexpected(ok.error());
        std::error_code ec;
        fs::rename(temporary, file, ec);
        if (ec) return std::unexpected(std::format("cannot replace {}: {}", file.string(), ec.message()));
        ++sealed;
    }
    return sealed;
}

std::expected<void, std::string> archiveScope(const fs::path& root, std::string_view scope, const fs::path& destination, std::span<const std::string> bodies,
                                              const BodyStore& source)
{
    std::error_code ec;
    if (fs::exists(destination, ec)) return std::unexpected(std::format("{} exists already", destination.string()));
    auto access = ScopeAccess::lock(root);
    if (!access) return std::unexpected(access.error());
    auto barrier = access->closed(scope);
    if (!barrier) return std::unexpected(barrier.error());
    if (!*barrier) return std::unexpected(std::format("scope '{}' must be sealed before archiving", scope));
    auto read = readScope(root, scope);
    if (!read) return std::unexpected(read.error());
    for (const ScopeSegment& s : read->segments)
        if (!s.sealed) return std::unexpected(std::format("{} is not sealed", s.name));
    fs::path temporary = destination;
    temporary += ".tmp";
    fs::remove_all(temporary, ec);   // what an interrupted run left
    if (ec) return std::unexpected(std::format("cannot clear {}: {}", temporary.string(), ec.message()));
    auto ok = build(root, *read, scope, temporary, bodies, source);
    if (ok)
        if (auto back = readArchive(temporary); !back) ok = std::unexpected(back.error());
    if (ok) {
        fs::rename(temporary, destination, ec);
        if (ec) ok = std::unexpected(std::format("cannot name {}: {}", destination.string(), ec.message()));
    }
    if (!ok) fs::remove_all(temporary, ec);
    return ok;
}

std::expected<std::vector<Event>, std::string> readArchive(const fs::path& archive)
{
    const auto manifest = bytesOf(archive / kManifest);
    if (!manifest) return std::unexpected(manifest.error());
    struct File
    {
        std::string path, id;
        std::uint64_t size = 0;
    };
    std::vector<File> files;
    bool schemaOk = false;
    try {
        json::withObject(*manifest, [&](simdjson::ondemand::object& obj) {
            for (auto f : obj) {
                const std::string key{json::keyOf(f)};
                auto v = f.value();
                if (key == "schema") schemaOk = json::toString(v) == kSchema;
                else if (key == "files") {
                    for (auto entry : v.get_array()) {
                        File file;
                        simdjson::ondemand::object o = entry.get_object();
                        for (auto m : o) {
                            const std::string k{json::keyOf(m)};
                            auto value = m.value();
                            if (k == "path") file.path = json::toString(value);
                            else if (k == "id") file.id = json::toString(value);
                            else if (k == "size") file.size = value.get_uint64();
                        }
                        files.push_back(std::move(file));
                    }
                }
            }
        });
    } catch (const simdjson::simdjson_error& err) {
        return std::unexpected(std::format("the manifest is not readable: {}", err.what()));
    }
    if (!schemaOk) return std::unexpected(std::format("not a {} manifest", kSchema));
    std::vector<Event> events;
    for (const File& file : files) {
        const fs::path relative{file.path};
        if (relative.is_absolute() || file.path.find("..") != std::string::npos) return std::unexpected(std::format("'{}' leaves the archive", file.path));
        const auto bytes = bytesOf(archive / relative);
        if (!bytes) return std::unexpected(bytes.error());
        if (bytes->size() != file.size || contentId(*bytes) != file.id) return std::unexpected(std::format("{} is not what the manifest names", file.path));
        if (relative.extension() != ".ndjson") continue;
        auto log = FileLog::read(archive / relative);
        if (!log) return std::unexpected(log.error());
        for (Event& e : log->since(0)) events.push_back(std::move(e));
    }
    return events;
}

}  // namespace sub0canvas::app
