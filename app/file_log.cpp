#include "file_log.hpp"
#include "event_log_codec.hpp"
#include "scope_dir.hpp"

#include "json_util.hpp"   // the library's one JSON writer and reader (CMake gives the app lib/src on its include path)

#include <cstdint>
#include <format>
#include <iterator>
#include <system_error>

namespace sub0canvas::app {

namespace {

constexpr std::string_view kSchema = "canvas-events-1";

std::string rawText(std::string_view raw)
{
    while (!raw.empty() && (raw.back() == ' ' || raw.back() == '\n' || raw.back() == '\t' || raw.back() == '\r')) raw.remove_suffix(1);
    return std::string{raw};
}

std::expected<FileLogHeader, std::string> parseHeader(std::string_view line)
{
    FileLogHeader h;
    bool schemaOk = false;
    json::Writer extra;
    extra.beginObject();
    bool anyExtra = false;
    try {
        json::withObject(line, [&](simdjson::ondemand::object& obj) {
            for (auto f : obj) {
                const std::string key{json::keyOf(f)};
                auto v = f.value();
                if (key == "schema") schemaOk = json::toString(v) == kSchema;
                else if (key == "document") h.document = json::toString(v);
                else if (key == "scope") h.scope = json::toString(v);
                else if (key == "class") h.retention = json::toString(v);
                else if (key == "sealed") h.sealed = v.get_bool();
                else if (key == "producers") {
                    for (auto p : v.get_object()) {
                        const std::string tool{json::keyOf(p)};
                        h.producers.emplace_back(tool, json::toString(p.value()));
                    }
                }
                else { extra.key(key).raw(rawText(v.raw_json())); anyExtra = true; }
            }
        });
    } catch (const simdjson::simdjson_error& err) {
        return std::unexpected(std::format("the first line is not a JSON object: {}", err.what()));
    }
    if (!schemaOk) return std::unexpected(std::format("the first line is not a {} header", kSchema));
    if (anyExtra) {
        extra.endObject();
        const std::string_view whole = extra.view();
        h.extra = std::string{whole.substr(1, whole.size() - 2)};
    }
    return h;
}

}  // namespace

std::string fileLogHeaderLine(const FileLogHeader& header)
{
    json::Writer members;   // written as an object, whose braces are stripped
    members.beginObject();
    if (!header.scope.empty()) members.kv("scope", std::string_view{header.scope});
    if (header.retention != "record") members.kv("class", std::string_view{header.retention});
    if (header.sealed) members.key("sealed").raw("true");
    members.endObject();
    const std::string_view whole = members.view();
    std::string extra{whole.substr(1, whole.size() - 2)};
    if (!header.extra.empty()) extra += (extra.empty() ? "" : ",") + header.extra;
    return eventsHeaderLine(header.document, header.producers, extra);
}

namespace {

/// Reads the file into `log`'s pieces: header, line offsets, the length of the whole lines, and how much torn tail follows them.
struct Scanned
{
    FileLogHeader header;
    std::vector<std::uint64_t> offsets;
    std::uint64_t whole = 0, torn = 0;
};

std::expected<Scanned, std::string> scanText(std::string_view text, std::vector<Event>* records = nullptr)
{
    Scanned out;
    const std::size_t lastNewline = text.rfind('\n');
    out.whole = lastNewline == std::string_view::npos ? 0 : lastNewline + 1;   // what follows is a torn write, whatever it holds
    out.torn = text.size() - out.whole;
    if (out.whole == 0) {
        if (out.torn != 0) return std::unexpected("the header line is torn: not a log");   // a file that never got a whole header line
        return out;
    }
    const std::size_t headerEnd = text.find('\n') + 1;
    auto header = parseHeader(text.substr(0, headerEnd - 1));
    if (!header) return std::unexpected(header.error());
    out.header = std::move(*header);
    auto events = parseEventLines(text.substr(headerEnd, out.whole - headerEnd), 2);
    if (!events) return std::unexpected(events.error());
    if (records) *records = std::move(*events);
    else
        for (std::size_t pos = headerEnd; pos < out.whole; pos = text.find('\n', pos) + 1) out.offsets.push_back(pos);
    return out;
}

std::expected<Scanned, std::string> scan(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::unexpected(std::format("cannot read {}", path.string()));
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    return scanText(text);
}

}  // namespace

std::expected<std::vector<Event>, std::string> scopedFileLogEvents(std::string_view text, std::string_view scope, bool sealed)
{
    std::vector<Event> events;
    auto scanned = scanText(text, &events);
    if (!scanned) return std::unexpected(scanned.error());
    if (scanned->header.scope != scope) return std::unexpected(std::format("not a segment of '{}'", scope));
    if (sealed && (!scanned->header.sealed || scanned->torn != 0))
        return std::unexpected(std::format("not a complete sealed segment of '{}'", scope));
    return events;
}

std::expected<FileLog, std::string> FileLog::read(const std::filesystem::path& path)
{
    auto s = scan(path);
    if (!s) return std::unexpected(s.error());
    FileLog log;
    log.path_ = path;
    log.header_ = std::move(s->header);
    log.offsets_ = std::move(s->offsets);
    log.end_ = s->whole;
    log.torn_ = s->torn;
    return log;
}

std::expected<FileLog, std::string> FileLog::open(const std::filesystem::path& path, FileLogHeader header)
{
    const auto scoped = hasScopeRoot(path.parent_path());
    if (!scoped) return std::unexpected(scoped.error());
    if (*scoped) return std::unexpected("use openScoped to write inside a scope root");
    return openImpl(path, std::move(header), {});
}

std::expected<FileLog, std::string> FileLog::openScoped(const std::filesystem::path& root, std::string_view scope, std::string_view writer,
                                                      FileLogHeader header)
{
    auto access = ScopeAccess::lock(root, true);
    if (!access) return std::unexpected(access.error());
    return access->openWriter(scope, writer, std::move(header));
}

std::expected<FileLog, std::string> FileLog::openImpl(const std::filesystem::path& path, FileLogHeader header, std::string_view scope)
{
    std::error_code ec;
    const bool exists = std::filesystem::exists(path, ec) && std::filesystem::file_size(path, ec) > 0;
    FileLog log;
    if (exists) {
        auto s = scan(path);
        if (!s) return std::unexpected(s.error());
        if (s->header.sealed) return std::unexpected(std::format("{} is sealed: it can be read, not appended to", path.string()));
        if (s->header.scope != scope) return std::unexpected("scoped segment must be opened at its declared scope");
        if (s->torn != 0) {
            std::filesystem::resize_file(path, s->whole, ec);   // cut back to the last whole line so the next append starts clean
            if (ec) return std::unexpected(std::format("cannot cut the torn tail of {}: {}", path.string(), ec.message()));
        }
        log.header_ = std::move(s->header);
        log.offsets_ = std::move(s->offsets);
        log.end_ = s->whole;
        log.torn_ = s->torn;
    } else {
        if (header.scope != scope || header.sealed) return std::unexpected("cannot create this writer segment");
        if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
        const std::string line = fileLogHeaderLine(header) + "\n";
        std::ofstream create(path, std::ios::binary | std::ios::trunc);
        create << line;
        create.flush();
        if (!create) return std::unexpected(std::format("cannot write {}", path.string()));
        log.header_ = std::move(header);
        log.end_ = line.size();
    }
    log.path_ = path;
    log.out_.open(path, std::ios::binary | std::ios::app);
    if (!log.out_) return std::unexpected(std::format("cannot open {} for appending", path.string()));
    return log;
}

void FileLog::append(const Event& e)
{
    // The seam returns nothing, so a refusal is kept too: a log that skipped one event and went on would hold a silent gap.
    if (const auto written = appendBatch({&e, 1}); !written && error_.empty()) error_ = written.error();
}

std::expected<void, std::string> FileLog::appendBatch(std::span<const Event> events)
{
    if (!error_.empty()) return std::unexpected(error_);
    if (!out_.is_open()) return std::unexpected("the log was opened for reading only");
    std::string bytes;
    std::vector<std::uint64_t> starts;
    for (const Event& e : events) {
        auto line = eventLine(e);
        if (!line) return std::unexpected(line.error());
        starts.push_back(end_ + bytes.size());
        bytes += *line;
    }
    out_.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out_.flush();
    if (!out_) {
        error_ = std::format("cannot append to {}", path_.string());
        return std::unexpected(error_);
    }
    offsets_.insert(offsets_.end(), starts.begin(), starts.end());
    end_ += bytes.size();
    return {};
}

std::vector<Event> FileLog::since(std::uint64_t from) const
{
    if (from >= offsets_.size()) return {};
    std::ifstream in(path_, std::ios::binary);
    if (!in) return {};
    std::string tail(end_ - offsets_[from], '\0');
    in.seekg(static_cast<std::streamoff>(offsets_[from]));
    if (!in.read(tail.data(), static_cast<std::streamsize>(tail.size()))) return {};
    return parseEventLines(tail).value_or(std::vector<Event>{});   // every line was parsed when the file was scanned or appended
}

}  // namespace sub0canvas::app
