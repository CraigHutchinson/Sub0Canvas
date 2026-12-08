#include "scope_archive.hpp"

#include "file_body_store.hpp"
#include "file_log.hpp"
#include "json_util.hpp"
#include "scope_dir.hpp"
#include "source_publication.hpp"
#include "sub0canvas/content_id.hpp"
#include "sub0canvas/scope_removal.hpp"

#include <algorithm>
#include <cstdint>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <random>
#include <set>
#include <system_error>

#ifndef _WIN32
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace sub0canvas::app {

namespace {

namespace fs = std::filesystem;

constexpr std::string_view kSchema = "canvas-archive-1";
constexpr const char* kManifest = "manifest.json";
constexpr const char* kSnapshot = "snapshot.json";

}  // namespace

std::expected<std::string, std::string> sourceSnapshot(std::string_view bundle)
{
    // A source snapshot has a separate authority from the store. Only source projection
    // fields cross this boundary, so unchecked layer items cannot outrun the store's tag policy.
    try {
        simdjson::dom::parser parser, turnParser;
        const simdjson::dom::array entries = parser.parse(bundle).get_array();
        struct Texts { std::set<std::string> needed, held; };
        std::set<std::string> paths;
        std::map<fs::path, Texts> documents;
        json::Writer out;
        out.beginArray();
        for (const auto entry : entries) {
            const auto object = entry.get_object().value();
            const std::string path(object["path"].get_string().value());
            const fs::path relative(path);
            const auto name = relative.filename().generic_string();
            if (name == "canvas.json") continue;
            if (relative.parent_path().filename() != "layers" || relative.has_root_path() || path.contains('\\') ||
                std::ranges::any_of(relative, [](const fs::path& part) { return part == "." || part == ".."; }) ||
                relative.generic_string() != path || !paths.insert(path).second)
                return std::unexpected("expected unique relative layers/turn-N.json paths in the snapshot bundle");
            const std::string text(object["text"].get_string().value());
            const simdjson::dom::object turn = turnParser.parse(text).get_object();
            if (turn["schema"].get_string().value() != "layered-doc-1") return std::unexpected("snapshot turns must be layered-doc-1");
            const auto number = turn["turn"].get_int64().value();
            if (number < 0 || number > std::numeric_limits<int>::max() || name != std::format("turn-{}.json", number)) return std::unexpected("snapshot turn number does not match its path");
            auto& contents = documents[relative.parent_path().parent_path()];
            const auto files = turn["files"].get_object().value();
            for (const auto [_, file] : files) {
                if (file["revision"].get_int64().value() < 1 || file["revisionId"].get_string().value().empty())
                    return std::unexpected("snapshot files must name a revision");
                contents.needed.emplace(file["textId"].get_string().value());
            }
            json::Writer source;
            source.beginObject().kv("schema", "layered-doc-1").kv("turn", number);
            source.kvRaw("files", simdjson::minify(files));
            source.kvRaw("blocks", simdjson::minify(turn["blocks"].get_array().value()));
            if (const auto textTable = turn["texts"]; textTable.error() != simdjson::NO_SUCH_FIELD) {
                const auto texts = textTable.get_object().value();
                for (const auto [id, value] : texts) {
                    if (contentId(value.get_string().value()) != id) return std::unexpected("snapshot text does not match its content identity");
                    contents.held.emplace(id);
                }
                source.kvRaw("texts", simdjson::minify(texts));
            }
            source.kv("eventsFrom", 0).kvRaw("layers", "{}").endObject();
            out.beginObject().kv("path", path).kv("text", source.view()).endObject();
        }
        if (paths.empty()) return std::unexpected("the snapshot bundle has no document turns");
        for (const auto& [_, contents] : documents) {
            if (!std::ranges::includes(contents.held, contents.needed)) return std::unexpected("the snapshot is missing a referenced source text");
            if (contents.held != contents.needed) return std::unexpected("the snapshot contains an unreferenced source text");
        }
        return out.endArray().take();
    } catch (const simdjson::simdjson_error&) {
        return std::unexpected("invalid layered document snapshot bundle");
    }
}

namespace {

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
    if (ec) return std::unexpected(std::format("cannot create {}: {}", file.parent_path().string(), ec.message()));
    auto out = sub0platform::AppendFile::open(file);
    if (!out) return std::unexpected(out.error().message);
    if (auto ok = out->truncate(0); !ok) return std::unexpected(ok.error().message);
    if (auto ok = out->append(bytes); !ok) return std::unexpected(ok.error().message);
    if (auto ok = out->sync(); !ok) return std::unexpected(ok.error().message);
    return {};
}

// A staging directory is owned only by the invocation that created it.
std::expected<fs::path, std::string> makeStagingDirectory(const fs::path& parent)
{
    std::error_code ec;
    fs::create_directories(parent, ec);
    if (ec) return std::unexpected(std::format("cannot create {}: {}", parent.string(), ec.message()));
    std::random_device random;
    for (int attempt = 0; attempt < 8; ++attempt) {
        const fs::path stage = parent / std::format(".canvas-archive-{:08x}{:08x}.tmp", random(), random());
        if (fs::create_directory(stage, ec)) return stage;
        if (ec && ec != std::errc::file_exists) return std::unexpected(std::format("cannot create {}: {}", stage.string(), ec.message()));
    }
    return std::unexpected(std::format("cannot reserve archive staging in {}", parent.string()));
}

#ifndef _WIN32
std::expected<void, std::string> syncDirectory(const fs::path& path)
{
    int fd;
    do { fd = ::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC); } while (fd < 0 && errno == EINTR);
    if (fd < 0) return std::unexpected(std::format("cannot open {} for sync: {}", path.string(), std::generic_category().message(errno)));
    int result;
    do { result = ::fsync(fd); } while (result != 0 && errno == EINTR);
    const int error = result == 0 ? 0 : errno;
    ::close(fd);
    if (error) return std::unexpected(std::format("cannot sync {}: {}", path.string(), std::generic_category().message(error)));
    return {};
}
#endif

std::expected<void, std::string> syncStagingDirectories(const fs::path& stage)
{
#ifndef _WIN32
    std::error_code ec;
    std::vector<fs::path> directories{stage};
    for (fs::recursive_directory_iterator it(stage, ec), end; !ec && it != end; it.increment(ec)) {
        if (fs::is_directory(it->symlink_status(ec))) directories.push_back(it->path());
        if (ec) break;
    }
    if (ec) return std::unexpected(std::format("cannot list {}: {}", stage.string(), ec.message()));
    for (auto it = directories.rbegin(); it != directories.rend(); ++it)
        if (auto ok = syncDirectory(*it); !ok) return ok;
#else
    // Sub0Platform flushes file contents on Windows. Directory entry persistence is platform-specific.
    (void)stage;
#endif
    return {};
}

std::expected<void, std::string> checkDestination(const fs::path& destination)
{
    std::error_code ec;
    const auto state = fs::symlink_status(destination, ec);
    if (fs::exists(state)) return std::unexpected(std::format("{} exists already", destination.string()));
    if (ec && ec != std::errc::no_such_file_or_directory)
        return std::unexpected(std::format("cannot inspect {}: {}", destination.string(), ec.message()));
    return {};
}

std::expected<std::set<std::string>, std::string> archiveFiles(const fs::path& dir)
{
    std::error_code ec;
    if (!fs::is_directory(fs::symlink_status(dir, ec))) return std::unexpected(std::format("{} is not an archive directory", dir.string()));
    std::set<std::string> files;
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        const auto state = it->symlink_status(ec);
        if (ec) break;
        if (fs::is_directory(state)) continue;
        const auto name = it->path().lexically_relative(dir).generic_string();
        if (!fs::is_regular_file(state)) return std::unexpected(std::format("{} is not a regular archive file", name));
        files.insert(name);
    }
    if (ec) return std::unexpected(std::format("cannot list {}: {}", dir.string(), ec.message()));
    return files;
}

std::expected<void, std::string> writeManifest(const fs::path& dir, std::string_view scope)
{
    auto files = archiveFiles(dir);
    if (!files) return std::unexpected(files.error());
    json::Writer w;
    w.beginObject().kv("schema", kSchema).kv("scope", scope).key("files").beginArray();
    for (const auto& name : *files) {
        const auto bytes = bytesOf(dir / name);
        if (!bytes) return std::unexpected(bytes.error());
        w.beginObject().kv("path", name).kv("id", contentId(*bytes)).kv("size", static_cast<std::int64_t>(bytes->size())).endObject();
    }
    w.endArray().endObject();
    return writeBytes(dir / kManifest, w.take());
}

std::expected<void, std::string> build(const fs::path& root, const ScopeContents& read, std::string_view scope, const fs::path& into,
                                       std::span<const std::string> bodies, const BodyStore& source)
{
    std::set<std::string> subjects;
    std::set<std::string> retainedBodies(bodies.begin(), bodies.end());
    for (const ScopeSegment& s : read.segments) {
        const auto bytes = bytesOf(root / s.name);
        if (!bytes) return std::unexpected(bytes.error());
        if (auto ok = writeBytes(into / s.name, *bytes); !ok) return ok;
        for (const Event& e : s.events) {
            subjects.insert(e.subject);
            if (e.kind != kSourcePublication) continue;
            auto id = sourcePublicationId(e, s.scope);
            if (!id) return std::unexpected("invalid scoped source publication");
            retainedBodies.insert(std::move(*id));
        }
    }
    FileLogHeader header;
    header.document = parentScope(scope);
    header.scope = header.document;
    header.sealed = true;
    std::string parent = fileLogHeaderLine(header) + "\n";
    for (const Event& e : read.others)
        if (e.kind != kSourcePublication && subjects.contains(e.subject)) parent += eventJson(e) + "\n";
    if (auto ok = writeBytes(into / "parent.ndjson", parent); !ok) return ok;
    for (const std::string& id : retainedBodies) {
        const auto body = source.get(id);
        if (!body || contentId(*body) != id) return std::unexpected(std::format("body {} is not held intact", id));
        if (auto ok = writeBytes(into / ".bodies" / bodyPath(id), *body); !ok) return ok;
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
                                              const BodyStore& source, std::string_view snapshot)
{
    std::string projection;
    if (!snapshot.empty()) {
        auto projected = sourceSnapshot(snapshot);
        if (!projected) return std::unexpected(projected.error());
        projection = std::move(*projected);
    }
    if (auto ok = checkDestination(destination); !ok) return ok;
    auto access = ScopeAccess::lock(root);
    if (!access) return std::unexpected(access.error());
    const fs::path parent = destination.has_parent_path() ? destination.parent_path() : fs::path{"."};
    const auto liveDestination = hasScopeRoot(parent);
    if (!liveDestination) return std::unexpected(liveDestination.error());
    if (*liveDestination) return std::unexpected("archive destination must be outside managed scope roots");
    auto barrier = access->closed(scope);
    if (!barrier) return std::unexpected(barrier.error());
    if (!*barrier) return std::unexpected(std::format("scope '{}' must be sealed before archiving", scope));
    auto read = readScope(root, scope);
    if (!read) return std::unexpected(read.error());
    for (const ScopeSegment& s : read->segments)
        if (!s.sealed) return std::unexpected(std::format("{} is not sealed", s.name));
    auto temporary = makeStagingDirectory(parent);
    if (!temporary) return std::unexpected(temporary.error());
    std::expected<void, std::string> ok;
    if (!projection.empty()) ok = writeBytes(*temporary / kSnapshot, projection);
    if (ok) ok = build(root, *read, scope, *temporary, bodies, source);
    if (ok)
        if (auto back = readArchive(*temporary); !back) ok = std::unexpected(back.error());
    if (ok) ok = syncStagingDirectories(*temporary);
    if (ok) ok = checkDestination(destination);
    std::error_code ec;
    if (ok) {
        fs::rename(*temporary, destination, ec);
        if (ec) ok = std::unexpected(std::format("cannot name {}: {}", destination.string(), ec.message()));
    }
    if (!ok) {
        fs::remove_all(*temporary, ec);
        return ok;
    }
#ifndef _WIN32
    // A failure here is reported after publication. Leave the complete archive in place.
    return syncDirectory(parent);
#else
    return {};
#endif
}

std::expected<VerifiedScopeArchive, std::string> readScopeArchive(const fs::path& archive)
{
    auto inventory = archiveFiles(archive);
    if (!inventory) return std::unexpected(inventory.error());
    if (!inventory->erase(kManifest) || !inventory->contains("parent.ndjson"))
        return std::unexpected("the archive requires manifest.json and parent.ndjson");
    const auto manifest = bytesOf(archive / kManifest);
    if (!manifest) return std::unexpected(manifest.error());

    struct File
    {
        std::string path, id;
        std::uint64_t size;
    };
    std::vector<File> files;
    std::string scope;
    try {
        simdjson::dom::parser parser;
        const simdjson::dom::object object = parser.parse(*manifest).get_object();
        if (object.size() != 3 || object["schema"].get_string().value() != kSchema)
            return std::unexpected(std::format("not a {} manifest", kSchema));
        scope = object["scope"].get_string().value();
        const simdjson::dom::array entries = object["files"].get_array().value();
        for (const auto entry : entries) {
            const auto item = entry.get_object().value();
            if (item.size() != 3) return std::unexpected("each manifest file requires path, id and size");
            files.push_back({std::string(item["path"].get_string().value()), std::string(item["id"].get_string().value()),
                             item["size"].get_uint64().value()});
        }
    } catch (const simdjson::simdjson_error& err) {
        return std::unexpected(std::format("the manifest is not readable: {}", err.what()));
    }
    if (!validScopeName(scope)) return std::unexpected(std::format("not a {} manifest with a valid scope", kSchema));

    VerifiedScopeArchive result;
    result.scope = scope;
    std::set<std::string> indexedSourceBodies, verifiedBodies;
    result.publication = contentId(*manifest);
    for (const File& file : files) {
        if (!inventory->erase(file.path)) return std::unexpected(std::format("{} is missing or listed twice", file.path));
        const fs::path relative{file.path};
        const auto bytes = bytesOf(archive / relative);
        if (!bytes) return std::unexpected(bytes.error());
        if (bytes->size() != file.size || contentId(*bytes) != file.id) return std::unexpected(std::format("{} is not what the manifest names", file.path));
        if (relative == fs::path(".bodies") / bodyPath(file.id)) {
            verifiedBodies.insert(file.id);
            continue;
        }
        if (file.path == kSnapshot) {
            const auto normalized = sourceSnapshot(*bytes);
            if (!normalized || *normalized != *bytes) return std::unexpected("the archived snapshot is not a source projection");
            result.snapshot = *bytes;
            continue;
        }

        const bool parent = file.path == "parent.ndjson";
        const std::string expectedScope = parent ? parentScope(scope) : relative.parent_path().generic_string();
        if (!parent && (relative.extension() != ".ndjson" || !validScopeName(expectedScope) ||
                        (expectedScope != scope && !expectedScope.starts_with(scope + '/'))))
            return std::unexpected(std::format("{} does not belong to scope '{}'", file.path, scope));
        auto records = scopedFileLogEvents(*bytes, expectedScope, true);
        if (!records) return std::unexpected(std::format("{}: {}", file.path, records.error()));
        for (const Event& event : *records) {
            if (event.kind != kSourcePublication) continue;
            if (parent) return std::unexpected("source publications must belong to a sealed archive segment");
            auto id = sourcePublicationId(event, expectedScope);
            if (!id) return std::unexpected("invalid archived source publication");
            indexedSourceBodies.insert(std::move(*id));
        }
        result.ownedEvents.insert(result.ownedEvents.end(), records->size(), !parent);
        result.events.insert(result.events.end(), std::make_move_iterator(records->begin()), std::make_move_iterator(records->end()));
    }
    if (!inventory->empty()) return std::unexpected(std::format("{} is absent from the manifest", *inventory->begin()));
    if (!std::ranges::includes(verifiedBodies, indexedSourceBodies))
        return std::unexpected("an indexed source body is missing from the verified archive");
    for (const auto& id : indexedSourceBodies)
        if (auto snapshot = readPublishedSourceSnapshot(archive / ".bodies", id); !snapshot) return std::unexpected(snapshot.error());
    return result;
}

std::vector<Event> VerifiedScopeArchive::scopedEvents() const
{
    std::vector<Event> result;
    for (std::size_t i = 0; i < events.size(); ++i)
        if (ownedEvents[i]) result.push_back(events[i]);
    return result;
}

std::expected<std::vector<Event>, std::string> readArchive(const fs::path& archive)
{
    auto result = readScopeArchive(archive);
    if (!result) return std::unexpected(result.error());
    return std::move(result->events);
}

}  // namespace sub0canvas::app
