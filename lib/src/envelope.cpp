#include "envelope.hpp"

#include <charconv>
#include <format>

namespace sub0canvas::envelope {

namespace {

constexpr std::size_t kMaxUnknownEchoed = 16, kMaxUnknownNameChars = 64;

std::int64_t num(std::size_t v) { return static_cast<std::int64_t>(v); }

}  // namespace

std::string stringValue(simdjson::ondemand::value v, const std::string& field)
{
    std::string_view s;
    if (v.get_string().get(s) != simdjson::SUCCESS) throw Failure{"bad-request", field, "must be a string"};
    return std::string{s};
}

std::int64_t wholeValue(simdjson::ondemand::value v, const std::string& field)
{
    std::int64_t n = 0;
    if (v.get_int64().get(n) != simdjson::SUCCESS || n < 0) throw Failure{"bad-request", field, "must be a whole number, zero or more"};
    return n;
}

bool boolValue(simdjson::ondemand::value v, const std::string& field)
{
    bool b = false;
    if (v.get_bool().get(b) != simdjson::SUCCESS) throw Failure{"bad-request", field, "must be true or false"};
    return b;
}

std::vector<std::string> stringList(simdjson::ondemand::value v, const std::string& field, std::size_t most)
{
    std::vector<std::string> out;
    simdjson::ondemand::array arr;
    if (v.get_array().get(arr) != simdjson::SUCCESS) throw Failure{"bad-request", field, "must be an array of strings"};
    for (auto item : arr) {
        std::string_view s;
        if (item.get_string().get(s) != simdjson::SUCCESS) throw Failure{"bad-request", field, "must be an array of strings"};
        if (out.size() >= most) throw Failure{"bad-request", field, "too many values (at most " + std::to_string(most) + ")"};
        out.emplace_back(s);
    }
    return out;
}

void parse(std::string_view text, std::string_view schema, Common& out,
           const std::function<bool(const std::string& name, simdjson::ondemand::value value)>& member)
{
    json::withObject(text, [&](simdjson::ondemand::object& obj) {
        for (auto field : obj) {
            const std::string key{json::keyOf(field)};
            simdjson::ondemand::value v = field.value();
            if (key == "schema") {
                if (const std::string s = stringValue(v, key); s != schema)
                    throw Failure{"unsupported-schema", key, "this server speaks " + std::string{schema} + ", not " + s};
            } else if (key == "op") out.op = stringValue(v, key);
            else if (key == "id") {
                json::Writer w;
                simdjson::ondemand::json_type t{};
                if (v.type().get(t) != simdjson::SUCCESS) throw Failure{"bad-request", key, "must be a string or a whole number"};
                std::string_view s;
                std::int64_t n = 0;
                if (t == simdjson::ondemand::json_type::string && v.get_string().get(s) == simdjson::SUCCESS) w.str(s);
                else if (t == simdjson::ondemand::json_type::number && v.get_int64().get(n) == simdjson::SUCCESS) w.num(n);
                else throw Failure{"bad-request", key, "must be a string or a whole number"};
                out.idJson = w.take();
            } else if (!member(key, v)) out.unknown.push_back(key);
        }
    });
}

std::string errorResponse(std::string_view schema, const std::string& op, const std::string& idJson, const Failure& failure)
{
    json::Writer w;
    w.beginObject().kv("schema", schema).kvBool("ok", false);
    if (!op.empty()) w.kv("op", op);
    if (!idJson.empty()) w.kvRaw("id", idJson);
    w.key("error").beginObject().kv("code", failure.code);
    if (!failure.field.empty()) w.kv("field", failure.field);
    w.kv("message", failure.message).endObject().endObject();
    return w.take();
}

void open(json::Writer& w, std::string_view schema, const Common& request)
{
    w.beginObject().kv("schema", schema).kvBool("ok", true).kv("op", request.op);
    if (!request.idJson.empty()) w.kvRaw("id", request.idJson);
}

void close(json::Writer& w, const Common& request, bool echo)
{
    if (echo && !request.unknown.empty()) {
        w.key("unknownFields").beginArray();
        for (std::size_t i = 0; i < request.unknown.size() && i < kMaxUnknownEchoed; ++i) w.str(request.unknown[i].substr(0, kMaxUnknownNameChars));
        w.endArray();
    }
    w.endObject();
}

std::size_t pageLimit(json::Writer& w, std::optional<std::int64_t> limit, std::size_t defaultItems, std::size_t maxItems)
{
    std::size_t n = defaultItems;
    bool clamped = false;
    if (limit) {
        if (*limit < 1) throw Failure{"bad-request", "limit", "must be at least 1"};
        n = static_cast<std::size_t>(*limit);
        if (n > maxItems) { n = maxItems; clamped = true; }
    }
    w.kv("limit", num(n));
    if (clamped) w.kvBool("clamped", true);
    return n;
}

void next(json::Writer& w, const std::optional<std::string>& token)
{
    w.key("next");
    if (token) w.str(*token); else w.null();
}

std::size_t tokenNumber(std::string_view token)
{
    if (token.empty()) throw Failure{"bad-cursor", "cursor", "not a cursor this server issued"};
    std::size_t n = 0;
    const auto [end, ec] = std::from_chars(token.data(), token.data() + token.size(), n);
    if (ec != std::errc{} || end != token.data() + token.size()) throw Failure{"bad-cursor", "cursor", "not a cursor this server issued"};
    return n;
}

std::size_t pageOffset(std::string_view token, std::string_view cut)
{
    const auto split = token.find('.');
    if (split == std::string_view::npos)
        throw Failure{"bad-cursor", "cursor", "not a cursor this server issued"};
    const auto offset = tokenNumber(token.substr(0, split));
    if (token.substr(split + 1) != cut)
        throw Failure{"gone", "cursor", "the answer changed since that page; retry without the cursor"};
    return offset;
}

std::string pageToken(std::size_t offset, std::string_view cut) { return std::format("{}.{}", offset, cut); }

}  // namespace sub0canvas::envelope
