#include "live_text.hpp"

#include "envelope.hpp"
#include "file_body_store.hpp"
#include "sub0canvas/content_id.hpp"
#include "json_util.hpp"
#include "sub0canvas/visibility.hpp"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <set>

namespace sub0canvas::app {

namespace {

using envelope::Failure;
namespace fs = std::filesystem;
constexpr std::int64_t kMaxOffset = 9007199254740991;
constexpr std::streamoff kPageSize = 64 * 1024;
constexpr std::size_t kMaxBodyBytes = 32 * 1024 * 1024;

bool regularFile(const fs::path& path)
{
    std::error_code ec;
    const auto status = fs::symlink_status(path, ec);
    if (ec == std::errc::no_such_file_or_directory || status.type() == fs::file_type::not_found) return false;
    if (ec || !fs::is_regular_file(status)) throw Failure{"not-available", "feeds", "expected a regular live text file"};
    return true;
}

bool channelName(std::string_view name)
{
    return !name.empty() && name.size() <= 100 && std::ranges::all_of(name, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
    });
}

std::string metadataText(simdjson::dom::element field, std::size_t max = 256)
{
    const auto text = field.get_string().value();
    if (text.empty() || text.size() > max || text.contains('\0')) throw Failure{"not-available", "feeds", "invalid live text metadata"};
    return std::string(text);
}

std::int64_t metadataNumber(simdjson::dom::element field)
{
    const auto value = field.get_int64().value();
    if (value < 0 || value > kMaxOffset) throw Failure{"not-available", "feeds", "invalid live text byte offset or usage"};
    return value;
}

std::optional<LiveTextChannel> metadataChannel(simdjson::dom::object entry, std::string_view name)
{
    const auto field = entry[name];
    if (field.error() == simdjson::NO_SUCH_FIELD) return std::nullopt;
    const auto channel = field.get_object().value();
    const auto file = metadataText(channel["file"].value(), 100);
    if (!channelName(file)) throw Failure{"not-available", "feeds", "invalid live text channel name"};
    return LiveTextChannel{file, metadataNumber(channel["start"].value())};
}

bool continuation(char byte) { return (static_cast<unsigned char>(byte) & 0xC0) == 0x80; }

std::string_view textPage(std::string_view text, std::string_view field)
{
    if (!text.empty() && continuation(text.front())) throw Failure{"bad-request", std::string(field), "offset splits a UTF-8 character"};
    if (text.size() > static_cast<std::size_t>(kPageSize)) {
        auto end = static_cast<std::size_t>(kPageSize);
        while (continuation(text[end])) --end;
        text = text.substr(0, end);
    }
    if (!simdjson::validate_utf8(text))
        throw Failure{"not-available", std::string(field), "text is not valid UTF-8 at the requested offset"};
    return text;
}

bool writeChannel(json::Writer& out, const fs::path& directory, std::string_view name,
                  const std::optional<LiveTextChannel>& channel, std::int64_t requested)
{
    const std::string field = "offsets." + std::string(name);
    if (requested > kMaxOffset) throw Failure{"bad-request", field, "offset exceeds the supported range"};
    if (!channel) {
        if (requested != 0) throw Failure{"not-available", field, "a published channel is missing"};
        return false;
    }
    const auto path = directory / channel->file;
    if (!regularFile(path)) throw Failure{"not-available", field, "the live text channel file is missing"};
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) throw Failure{"not-available", field, "cannot open the live text channel"};
    const std::streamoff size = input.tellg();
    if (size < 0 || size > kMaxOffset - channel->start) throw Failure{"not-available", field, "live text exceeds the supported size"};
    const auto offset = std::max(requested, channel->start);
    const auto relative = offset - channel->start;
    if (relative > size) throw Failure{"bad-request", field, "offset is beyond the published text"};
    const auto remaining = size - relative;
    std::string text(static_cast<std::size_t>(std::min(remaining, kPageSize + 1)), '\0');
    if (!input.seekg(relative).read(text.data(), static_cast<std::streamsize>(text.size())))
        throw Failure{"not-available", field, "live text changed while the page was read"};
    if (!text.empty() && continuation(text.front()) && offset == channel->start)
        throw Failure{"not-available", field, "live text begins inside a UTF-8 character"};
    const auto page = textPage(text, field);
    if (!page.empty() || offset > requested) {
        out.key(name).beginObject().kv("offset", offset).kv("text", page);
        if (offset > requested) out.kvBool("cut", true);
        out.endObject();
    }
    return static_cast<std::streamoff>(page.size()) < remaining;
}

bool visibleTranscript(const StoredItem& item, const Store& store, std::span<const std::string> prefixes)
{
    return item.item.layer == "control" && item.item.kind == "transcript" && !hiddenStoreItem(store, prefixes, item.item.key);
}

std::pair<std::string, std::string> transcriptBodyIds(const StoredItem& item)
{
    simdjson::dom::parser parser;
    std::string thinking, answer;
    try {
        const auto data = parser.parse(item.data).get_object().value();
        const auto bodyId = [&](std::string_view name) {
            auto value = data[name];
            if (value.error() == simdjson::NO_SUCH_FIELD) return std::string{};
            const auto id = value.get_string().value();
            if (id.size() != 40 || id.find_first_not_of("0123456789abcdef") != std::string_view::npos)
                throw Failure{"not-available", "key", "invalid saved transcript body references"};
            return std::string(id);
        };
        thinking = bodyId("thinkingTextId");
        answer = bodyId("answerTextId");
    } catch (const simdjson::simdjson_error&) {
        throw Failure{"not-available", "key", "invalid saved transcript body references"};
    }
    if (thinking.empty() && answer.empty()) throw Failure{"not-available", "key", "the saved transcript has no body references"};
    return {std::move(thinking), std::move(answer)};
}

}  // namespace

void LiveTextIndex::refresh(const fs::path& directory)
{
    if (directory.empty()) return;
    const auto path = directory / "feeds.json";
    if (!regularFile(path)) {
        input_.clear();
        feeds_.clear();
        return;
    }
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = input.tellg();
    if (size < 0 || size > 64 * 1024) throw Failure{"not-available", "feeds", "cannot read the bounded live text index"};
    std::string bytes(static_cast<std::size_t>(size), '\0');
    if (!input.seekg(0).read(bytes.data(), static_cast<std::streamsize>(bytes.size())) || input.peek() != std::char_traits<char>::eof() || input.bad())
        throw Failure{"not-available", "feeds", "the live text index changed while reading"};
    if (!bytes.empty() && bytes == input_) return;

    std::vector<LiveTextFeed> result;
    std::set<std::string> keys;
    simdjson::dom::parser parser;
    try {
        const auto entries = parser.parse(bytes).get_array().value();
        for (auto value : entries) {
            const auto entry = value.get_object().value();
            LiveTextFeed feed;
            feed.key = metadataText(entry["key"].value());
            feed.subject = metadataText(entry["subject"].value());
            if (!keys.insert(feed.key).second || keys.size() > 128) throw Failure{"not-available", "feeds", "duplicate or excess live text feeds"};
            feed.label = metadataText(entry["label"].value());
            feed.phase = metadataText(entry["phase"].value());
            if (feed.phase != "waiting" && feed.phase != "thinking" && feed.phase != "answering" && feed.phase != "ended")
                throw Failure{"not-available", "feeds", "invalid live text phase"};
            feed.thinking = metadataChannel(entry, "thinking");
            feed.answer = metadataChannel(entry, "answer");
            if (const auto record = entry["record"]; record.error() != simdjson::NO_SUCH_FIELD) {
                const auto fields = record.get_object().value();
                if (feed.phase != "ended" || metadataText(fields["key"].value()) != feed.key)
                    throw Failure{"not-available", "feeds", "the durable record must match the ended live text feed"};
                feed.recordDocument = metadataText(fields["document"].value());
                feed.recordLayer = metadataText(fields["layer"].value());
            }
            if (const auto usage = entry["usage"]; usage.error() != simdjson::NO_SUCH_FIELD) {
                const auto fields = usage.get_object().value();
                feed.used = metadataNumber(fields["used"].value());
                feed.limit = metadataNumber(fields["limit"].value());
            }
            result.push_back(std::move(feed));
        }
    } catch (const simdjson::simdjson_error&) {
        throw Failure{"not-available", "feeds", "invalid live text index"};
    }
    input_ = std::move(bytes);
    feeds_ = std::move(result);
}

bool visibleLiveTextFeed(const LiveTextFeed& feed, const Store& store, std::span<const std::string> hiddenPrefixes)
{
    return !hiddenStoreItem(store, hiddenPrefixes, feed.subject) && !hiddenStoreItem(store, hiddenPrefixes, feed.key);
}

void writeLiveTextPage(json::Writer& out, const fs::path& directory, const LiveTextFeed& feed,
                       std::int64_t thinkingOffset, std::int64_t answerOffset)
{
    out.kv("key", feed.key).kv("phase", feed.phase);
    const bool moreThinking = writeChannel(out, directory, "thinking", feed.thinking, thinkingOffset);
    const bool moreAnswer = writeChannel(out, directory, "answer", feed.answer, answerOffset);
    if (moreThinking || moreAnswer) out.kvBool("more", true);
    if (!feed.recordDocument.empty()) {
        out.key("record").beginObject().kv("document", feed.recordDocument).kv("layer", feed.recordLayer).kv("key", feed.key).endObject();
    }
    if (feed.used) out.key("usage").beginObject().kv("used", *feed.used).kv("limit", *feed.limit).endObject();
}

void writeSavedTranscript(json::Writer& out, const fs::path& bodies, const Store& store,
                          std::span<const std::string> hiddenPrefixes, std::string_view key,
                          std::optional<std::pair<std::int64_t, std::int64_t>> offsets)
{
    const auto* item = store.item(key);
    if (!item || !visibleTranscript(*item, store, hiddenPrefixes))
        throw Failure{"not-found", "key", "saved transcript unavailable"};
    const auto [thinking, answer] = transcriptBodyIds(*item);
    out.kv("key", key).kv("title", item->item.title).kv("version", contentId(item->data));
    if (!offsets) return;
    const FileBodyStore source(bodies);
    const auto channel = [&](std::string_view name, const std::string& id, std::int64_t offset) {
        const std::string field = "offsets." + std::string(name);
        if (id.empty()) {
            if (offset != 0) throw Failure{"bad-request", field, "offset is beyond the saved text"};
            return false;
        }
        const auto body = source.get(id, kMaxBodyBytes);
        if (!body) throw Failure{"not-available", std::string(name), "saved text unavailable, damaged or beyond the body size limit"};
        if (std::cmp_greater(offset, body->size())) throw Failure{"bad-request", field, "offset is beyond the saved text"};
        const auto rest = std::string_view(*body).substr(static_cast<std::size_t>(offset));
        const auto page = textPage(rest, field);
        if (!page.empty()) out.key(name).beginObject().kv("offset", offset).kv("text", page).endObject();
        return page.size() < rest.size();
    };
    const bool moreThinking = channel("thinking", thinking, offsets->first);
    const bool moreAnswer = channel("answer", answer, offsets->second);
    if (moreThinking || moreAnswer) out.kvBool("more", true);
}

std::expected<void, std::string> writeReplayTranscripts(json::Writer& out, const fs::path& bodies, const Store& store,
    std::span<const std::string> hiddenPrefixes, std::size_t maxExportBytes)
{
    const auto control = store.state().layers.find("control");
    if (control == store.state().layers.end()) return {};
    std::set<std::string> ids;
    bool started = false;
    for (const auto* item : control->second) {
        if (!visibleTranscript(*item, store, hiddenPrefixes)) continue;
        if (!started) {
            out.key("transcripts").beginArray();
            started = true;
        }
        out.beginObject().kv("key", item->item.key).kv("title", item->item.title).kv("version", contentId(item->data));
        try {
            auto [thinking, answer] = transcriptBodyIds(*item);
            if (!thinking.empty()) {
                out.kv("thinkingTextId", thinking);
                ids.insert(std::move(thinking));
            }
            if (!answer.empty()) {
                out.kv("answerTextId", answer);
                ids.insert(std::move(answer));
            }
        } catch (const Failure&) {
            out.kvBool("unavailable", true);
        }
        out.endObject();
        if (out.view().size() >= maxExportBytes) return std::unexpected("the replay export exceeds 64 MiB");
    }
    if (!started) return {};
    out.endArray().key("bodies").beginObject();
    const FileBodyStore source(bodies);
    for (const auto& id : ids) {
        const auto body = source.get(id, kMaxBodyBytes);
        if (!body || !simdjson::validate_utf8(*body)) continue;
        out.kv(id, *body);
        if (out.view().size() >= maxExportBytes) return std::unexpected("the replay export exceeds 64 MiB");
    }
    out.endObject();
    return {};
}

}  // namespace sub0canvas::app
