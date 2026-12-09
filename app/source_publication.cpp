#include "source_publication.hpp"

#include "file_body_store.hpp"
#include "file_log.hpp"
#include "json_util.hpp"
#include "scope_archive.hpp"
#include "sub0canvas/content_id.hpp"

#include <cstdint>
#include <fstream>
#include <limits>
#include <utility>

namespace sub0canvas::app {

namespace {
constexpr std::string_view kSourceWriter = "source-snapshots";
}

std::string sourcePublicationSubject(std::string_view scope)
{
    return "source/" + std::string(scope);
}

std::optional<std::string> sourcePublicationId(const Event& event, std::string_view scope)
{
    if (event.kind != kSourcePublication || event.writer.ns != scope || event.writer.writer != kSourceWriter ||
        event.subject != sourcePublicationSubject(scope)) return std::nullopt;
    try {
        simdjson::dom::parser parser;
        const auto fields = parser.parse(event.payload).get_object().value();
        const auto id = fields["sequence"].get_string().value();
        if (fields.size() != 1 || id.size() != 40 || id.find_first_not_of("0123456789abcdef") != std::string_view::npos)
            return std::nullopt;
        return std::string(id);
    } catch (const simdjson::simdjson_error&) {
        return std::nullopt;
    }
}

std::expected<std::string, std::string> readSourceSnapshotBundle(const std::filesystem::path& bundle)
{
    std::ifstream input(bundle, std::ios::binary | std::ios::ate);
    const std::streamoff size = input.tellg();
    if (size < 0 || std::cmp_greater(size, kMaxSourceSnapshotBytes))
        return std::unexpected("cannot read a source snapshot bundle up to 32 MiB");
    std::string bytes(static_cast<std::size_t>(size), '\0');
    if (!input.seekg(0).read(bytes.data(), size) || input.peek() != std::char_traits<char>::eof() || input.bad())
        return std::unexpected("source snapshot changed while reading");
    return bytes;
}

std::expected<std::string, std::string> publishSourceSnapshot(const std::filesystem::path& root, std::string_view scope,
                                                             const std::filesystem::path& bundle)
{
    auto bytes = readSourceSnapshotBundle(bundle);
    if (!bytes) return std::unexpected(bytes.error());
    const auto projected = sourceSnapshot(*bytes);
    if (!projected) return std::unexpected(projected.error());
    if (projected->size() > kMaxSourceSnapshotBytes) return std::unexpected("source projection exceeds 32 MiB");
    FileLogHeader header;
    header.document = scope;
    auto log = FileLog::openScoped(root, scope, kSourceWriter, std::move(header));
    if (!log) return std::unexpected(log.error());

    std::uint64_t lamport = 1;
    std::optional<std::string> head;
    if (log->size()) {
        const auto tail = log->since(log->size() - 1);
        if (tail.size() != 1 || !(head = sourcePublicationId(tail.front(), scope)))
            return std::unexpected("the source publication segment has an invalid tail");
        if (tail.front().lamport == std::numeric_limits<std::uint64_t>::max())
            return std::unexpected("the source publication clock is exhausted");
        lamport = tail.front().lamport + 1;
    }
    FileBodyStore bodies(root / ".bodies");
    const auto id = bodies.put(*projected);
    if (!id) return std::unexpected(id.error());
    if (head == *id) return id;
    json::Writer payload;
    log->append(Event{std::string(kSourcePublication), {std::string(scope), std::string(kSourceWriter)}, lamport,
                      sourcePublicationSubject(scope), {}, payload.beginObject().kv("sequence", *id).endObject().take(), {}});
    if (!log->error().empty()) return std::unexpected(log->error());
    return id;
}

std::expected<std::string, std::string> readPublishedSourceSnapshot(const std::filesystem::path& bodies, std::string_view id)
{
    auto snapshot = FileBodyStore(bodies).get(id, kMaxSourceSnapshotBytes);
    if (!snapshot) return std::unexpected("the indexed source body is missing or damaged");
    const auto projected = sourceSnapshot(*snapshot);
    if (!projected || *projected != *snapshot) return std::unexpected("the indexed source body is not a source projection");
    return std::move(*snapshot);
}

void SourcePublications::rebuild(std::span<const Event> ordered, std::string_view scope)
{
    head.clear();
    versions.clear();
    for (const Event& event : ordered) {
        if (auto id = sourcePublicationId(event, scope)) {
            head = *id;
            versions.insert(std::move(*id));
        }
    }
}

}  // namespace sub0canvas::app
