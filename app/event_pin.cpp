#include "event_pin.hpp"

#include "json_util.hpp"

#include <simdjson.h>

#include <cstdint>

namespace sub0canvas::io {
namespace {

constexpr std::string_view kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
constexpr std::size_t kMaxPinBytes = 64 * 1024;

std::string base64url(std::string_view bytes)
{
    std::string out;
    std::uint32_t held = 0;
    int bits = 0;
    for (const char c : bytes) {
        held = (held << 8) | static_cast<unsigned char>(c);
        bits += 8;
        while (bits >= 6) {
            bits -= 6;
            out += kAlphabet[(held >> bits) & 63];
        }
    }
    if (bits > 0) out += kAlphabet[(held << (6 - bits)) & 63];
    return out;
}

std::optional<std::string> fromBase64url(std::string_view text)
{
    std::string out;
    std::uint32_t held = 0;
    int bits = 0;
    for (const char c : text) {
        const auto value = kAlphabet.find(c);
        if (value == std::string_view::npos) return std::nullopt;
        held = (held << 6) | static_cast<std::uint32_t>(value);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += static_cast<char>((held >> bits) & 255);
        }
    }
    return out;
}

}  // namespace

std::string encodePin(const EventPin& pin)
{
    json::Writer w;
    w.beginObject().kv("v", 1).kv("scope", pin.scope).kv("document", "source").kv("sequence", pin.sequence).kv("version", pin.version)
        .kvRaw("frontier", pin.frontier.toJson()).endObject();
    return base64url(w.view());
}

std::optional<EventPin> decodePin(std::string_view text)
{
    if (text.empty() || text.size() > kMaxPinBytes) return std::nullopt;
    const auto bytes = fromBase64url(text);
    if (!bytes) return std::nullopt;
    EventPin pin;
    std::string frontier;
    try {
        json::withObject(*bytes, [&](simdjson::ondemand::object& object) {
            for (auto field : object) {
                const std::string_view key = json::keyOf(field);
                simdjson::ondemand::value value = field.value();
                if (key == "scope") pin.scope = json::toString(value);
                else if (key == "sequence") pin.sequence = json::toString(value);
                else if (key == "version") pin.version = json::toString(value);
                else if (key == "frontier") frontier = std::string_view(value.raw_json());
            }
        });
    } catch (const simdjson::simdjson_error&) {
        return std::nullopt;
    }
    auto read = Frontier::fromJson(frontier);
    if (!read) return std::nullopt;
    pin.frontier = std::move(*read);
    if (encodePin(pin) != text) return std::nullopt;   // one spelling for one cut, so that pins compare by their bytes
    return pin;
}

}  // namespace sub0canvas::io
