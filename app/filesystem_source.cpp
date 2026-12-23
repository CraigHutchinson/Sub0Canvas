#include "filesystem_source.hpp"

#include <cstdint>
#include <fstream>
#include <iterator>
#include <set>
#include <system_error>

namespace sub0canvas::app {
namespace {

namespace fs = std::filesystem;

bool missing(const std::error_code& error)
{
    return error == std::errc::no_such_file_or_directory || error == std::errc::not_a_directory;
}

}  // namespace

std::optional<fs::path> linkIn(const fs::path& directory)
{
    std::error_code error;
    const auto status = fs::symlink_status(directory, error);
    if (fs::is_symlink(status)) return directory;
    if (!fs::is_directory(status)) return std::nullopt;
    for (fs::recursive_directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
        if (fs::is_symlink(it->symlink_status(error))) return it->path();
    return std::nullopt;
}

FileSystemSource::FileSystemSource(const fs::path& root)
{
    std::error_code error;
    auto directory = fs::canonical(root, error);
    if (!error && fs::is_directory(directory, error)) root_ = std::move(directory);
}

std::optional<fs::path> FileSystemSource::pathOf(std::string_view relative) const
{
    if (root_.empty() || relative.contains('\0')) return std::nullopt;
    const fs::path path = fs::path(std::u8string(relative.begin(), relative.end()));
    if (path.has_root_path()) return std::nullopt;
    for (const auto& segment : path)
        if (segment == "..") return std::nullopt;
    auto normalized = path.lexically_normal();
    if (normalized.filename().empty()) normalized = normalized.parent_path();
    if (normalized.empty() || normalized == ".") return root_;
    const auto candidate = root_ / normalized;
    std::error_code error;
    const auto canonical = fs::weakly_canonical(candidate, error);
    if (error || canonical != candidate) return std::nullopt;
    return candidate;
}

FileStat FileSystemSource::stat(std::string_view relative) const
{
    const auto path = pathOf(relative);
    if (!path) return {};
    std::error_code error;
    const auto status = fs::symlink_status(*path, error);
    if (error) return {missing(error) ? Presence::absent : Presence::unknown};
    if (!fs::is_regular_file(status)) return {Presence::absent};
    const auto size = fs::file_size(*path, error);
    if (error) return {};
    const auto modified = fs::last_write_time(*path, error);
    if (error) return {};
    return {Presence::present, size, static_cast<std::int64_t>(modified.time_since_epoch().count())};
}

FileText FileSystemSource::readOne(const FileRef& ref) const
{
    if (ref.revision != kWorktreeRevision) return FileText::unknown();
    const auto path = pathOf(ref.path);
    if (!path) return FileText::unknown();
    std::error_code error;
    const auto status = fs::symlink_status(*path, error);
    if (error) return missing(error) ? FileText::missing() : FileText::unknown();
    if (!fs::is_regular_file(status)) return FileText::missing();

    std::ifstream input(*path, std::ios::binary);
    if (!input) return FileText::unknown();
    try {
        input.exceptions(std::ios::badbit);
        std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        return FileText::known(std::move(text));
    } catch (const std::ios_base::failure&) {
        return FileText::unknown();
    }
}

std::vector<FileText> FileSystemSource::read(const std::vector<FileRef>& refs) const
{
    std::vector<FileText> result;
    result.reserve(refs.size());
    for (const auto& ref : refs) result.push_back(readOne(ref));
    return result;
}

Listing FileSystemSource::list(const std::string& revision, const Scope& scope) const
{
    if (revision != kWorktreeRevision || root_.empty()) return {};
    std::set<std::string> paths;
    const Scope roots = scope.empty() ? Scope{""} : scope;
    const auto add = [&](const fs::path& path) {
        const auto name = path.lexically_relative(root_).generic_u8string();
        paths.emplace(name.begin(), name.end());
    };

    for (const auto& entry : roots) {
        const auto path = pathOf(entry);
        if (!path) return {};
        std::error_code error;
        const auto status = fs::symlink_status(*path, error);
        if (missing(error)) continue;
        if (error) return {};
        if (fs::is_regular_file(status)) {
            add(*path);
            continue;
        }
        if (!fs::is_directory(status)) continue;
        for (fs::recursive_directory_iterator it(*path, error), end; !error && it != end; it.increment(error)) {
            // A repository's own store and the writers' claim book are not the project's content.
            if (it->path().filename() == ".git" || it->path().filename() == ".sub0canvas-lock") it.disable_recursion_pending();
            else if (fs::is_regular_file(it->symlink_status(error))) add(it->path());
        }
        if (error) return {};
    }
    return {true, {paths.begin(), paths.end()}};
}

History FileSystemSource::history(const std::string& to, const Scope& scope, std::size_t) const
{
    return singleRevisionHistory(to, list(to, scope));
}

std::optional<std::vector<PathChange>> FileSystemSource::changes(const std::string&, const std::string&) const
{
    return std::nullopt;
}

std::optional<std::string> FileSystemSource::resolve(const std::string& name) const
{
    return !root_.empty() && name == kWorktreeRevision ? std::optional<std::string>(name) : std::nullopt;
}

}  // namespace sub0canvas::app
