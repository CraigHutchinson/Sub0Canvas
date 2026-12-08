#include "sub0canvas/frontier.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <cstdint>
#include <format>

namespace sub0canvas {

std::uint64_t Frontier::seen(const WriterId& writer) const
{
    const auto it = writers_.find(writer);
    return it == writers_.end() ? 0 : it->second;
}

void Frontier::raise(const WriterId& writer, std::uint64_t lamport)
{
    if (lamport == 0) return;
    std::uint64_t& held = writers_[writer];
    held = std::max(held, lamport);
}

void Frontier::join(const Frontier& other)
{
    for (const auto& [writer, lamport] : other.writers_) raise(writer, lamport);
}

std::string Frontier::toJson() const
{
    json::Writer w;
    w.beginObject().kv("format", "frontier-1").key("writers").beginArray();
    for (const auto& [writer, lamport] : writers_)
        w.beginObject().kv("namespace", writer.ns).kv("writer", writer.writer).kv("lamport", static_cast<std::int64_t>(lamport)).endObject();
    w.endArray().endObject();
    return w.take();
}

std::expected<Frontier, std::string> Frontier::fromJson(std::string_view text)
{
    Frontier out;
    bool formatOk = false, haveWriters = false, badEntry = false;
    try {
        json::withObject(text, [&](simdjson::ondemand::object& obj) {
            for (auto field : obj) {
                const std::string_view key = json::keyOf(field);
                auto value = field.value();
                if (key == "format") formatOk = json::toString(value) == "frontier-1";
                else if (key == "writers") {
                    haveWriters = true;
                    for (auto item : value.get_array()) {
                        WriterId id;
                        std::uint64_t lamport = 0;
                        bool haveWriter = false;
                        for (auto f : item.get_object()) {
                            const std::string_view k = json::keyOf(f);
                            auto v = f.value();
                            if (k == "namespace") id.ns = json::toString(v);
                            else if (k == "writer") { id.writer = json::toString(v); haveWriter = true; }
                            else if (k == "lamport") lamport = v.get_uint64();
                        }
                        if (!haveWriter || lamport == 0) badEntry = true;
                        out.raise(id, lamport);
                    }
                }
            }
        });
    } catch (const simdjson::simdjson_error& e) {
        return std::unexpected(std::format("not a frontier: {}", e.what()));
    }
    if (badEntry) return std::unexpected("a frontier entry needs a writer and a lamport value of at least 1");
    if (!formatOk) return std::unexpected("not a frontier-1 text (format member missing or different)");
    if (!haveWriters) return std::unexpected("a frontier-1 text needs a writers list");
    return out;
}

}  // namespace sub0canvas
