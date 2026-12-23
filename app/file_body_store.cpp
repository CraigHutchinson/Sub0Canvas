#include "file_body_store.hpp"

#include "sub0canvas/content_id.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <random>
#include <system_error>
#include <utility>

namespace sub0canvas::app {

namespace {

/// Only a content id may become a file name: 40 lower-case hex digits.
bool isContentId(std::string_view id) { return id.size() == 40 && id.find_first_not_of("0123456789abcdef") == std::string_view::npos; }

}  // namespace

std::filesystem::path bodyPath(std::string_view id) { return std::filesystem::path(id.substr(0, 2)) / id.substr(2); }

std::optional<std::string> FileBodyStore::get(std::string_view id) const
{
    return get(id, std::string{}.max_size());
}

std::optional<std::string> FileBodyStore::get(std::string_view id, std::size_t maxBytes) const
{
    if (!isContentId(id)) return std::nullopt;
    std::ifstream in(dir_ / bodyPath(id), std::ios::binary | std::ios::ate);
    const std::streamoff size = in.tellg();
    if (size < 0 || std::cmp_greater(size, std::min(maxBytes, std::string{}.max_size()))) return std::nullopt;
    std::string body(static_cast<std::size_t>(size), '\0');
    if (!in.seekg(0).read(body.data(), size) || in.peek() != std::char_traits<char>::eof() || in.bad()) return std::nullopt;
    if (contentId(body) != id) return std::nullopt;   // damaged: never passed off as the body
    return body;
}

std::expected<std::string, std::string> FileBodyStore::put(std::string_view body)
{
    const std::string id = contentId(body);
    if (get(id)) return id;
    const std::filesystem::path path = dir_ / bodyPath(id);
    std::error_code ec;
    for (const auto& folder : {dir_, path.parent_path()})
        if (std::filesystem::is_symlink(std::filesystem::symlink_status(folder, ec)))
            return std::unexpected(std::format("{} is a link: remove it", folder.string()));
    std::filesystem::create_directories(path.parent_path(), ec);
    std::random_device random;   // two writers of one body must not share a temporary
    std::filesystem::path temporary = path;
    temporary += std::format(".{:08x}{:08x}.tmp", random(), random());
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out.write(body.data(), static_cast<std::streamsize>(body.size()));
        out.flush();
        if (!out) {
            std::filesystem::remove(temporary, ec);
            return std::unexpected(std::format("cannot write {}", temporary.string()));
        }
    }
    std::filesystem::rename(temporary, path, ec);
    if (ec) {
        const std::string why = ec.message();
        std::filesystem::remove(temporary, ec);
        if (!get(id)) return std::unexpected(std::format("cannot name {}: {}", path.string(), why));   // else another writer put it first
    }
    return id;
}

}  // namespace sub0canvas::app
