#include "sub0canvas/body_store.hpp"

#include "sub0canvas/content_id.hpp"

namespace sub0canvas {

std::expected<std::string, std::string> MemoryBodyStore::put(std::string_view body)
{
    std::string id = contentId(body);
    bodies_.try_emplace(id, body);
    return id;
}

std::optional<std::string> MemoryBodyStore::get(std::string_view id) const
{
    const auto it = bodies_.find(id);
    if (it == bodies_.end()) return std::nullopt;
    return it->second;
}

}  // namespace sub0canvas
