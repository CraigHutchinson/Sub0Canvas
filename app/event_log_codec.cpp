#include "event_log_codec.hpp"

#include <simdjson.h>

#include <format>

namespace sub0canvas::app {

std::expected<std::string, std::string> eventLine(const Event& e)
{
    std::string line = eventJson(e);
    if (line.find('\n') != std::string::npos) return std::unexpected(std::format("event {} {}: its JSON holds a newline", e.kind, e.subject));
    if (!simdjson::validate_utf8(line.data(), line.size())) return std::unexpected(std::format("event {}: its text is not valid UTF-8", e.kind));
    line += '\n';
    return line;
}

std::expected<std::vector<Event>, std::string> parseEventLines(std::string_view text, std::size_t firstLine)
{
    std::vector<Event> out;
    for (std::size_t pos = 0, number = firstLine; pos < text.size(); ++number) {
        const std::size_t nl = text.find('\n', pos);
        if (nl == std::string_view::npos) return std::unexpected(std::format("line {} has no newline", number));
        auto e = parseEvent(text.substr(pos, nl - pos));
        if (!e) return std::unexpected(std::format("line {}: {}", number, e.error()));
        out.push_back(std::move(*e));
        pos = nl + 1;
    }
    return out;
}

}  // namespace sub0canvas::app
