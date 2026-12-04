#include "browse_session.hpp"

#include "sub0canvas/blocks.hpp"
#include "sub0canvas/doc_layers.hpp"
#include <simdjson.h>

#include <algorithm>

namespace sub0canvas::io {
namespace {

constexpr std::size_t kPage = 128;
constexpr std::size_t kMaxText = 256 * 1024;
constexpr std::size_t kFolderCache = 32;

}  // namespace

BrowseSession::BrowseSession(app::GitSource source, std::string revision)
    : source_(std::move(source)), revision_(std::move(revision))
{
}

std::expected<BrowseSession, BrowseError> BrowseSession::open(std::string repo, const std::string& revision, GitAccess access)
{
    app::GitSource source(std::move(repo), access);
    if (access == GitAccess::libgit2 && !source.hasNativeAccess()) return std::unexpected(BrowseError::openUnavailable);
    auto resolved = source.resolve(revision);
    if (!resolved) return std::unexpected(BrowseError::openUnavailable);
    return BrowseSession(std::move(source), std::move(*resolved));
}

bool BrowseSession::validPath(std::string_view path)
{
    if (path.size() > 1024 || path.starts_with('/') || path.ends_with('/') || path.find_first_of("\\\r\n") != path.npos
        || path.contains('\0')) return false;
    while (!path.empty()) {
        const auto separator = path.find('/');
        const auto segment = path.substr(0, separator);
        if (segment.empty() || segment == "." || segment == "..") return false;
        if (separator == path.npos) break;
        path.remove_prefix(separator + 1);
    }
    return true;
}

const std::vector<app::GitEntry>* BrowseSession::cachedFolder(std::string_view path)
{
    const auto it = std::ranges::find(folders_, path, &Folder::first);
    if (it == folders_.end()) return nullptr;
    folders_.splice(folders_.begin(), folders_, it);
    return &folders_.front().second;
}

std::expected<BrowsePage, BrowseError> BrowseSession::tree(std::string_view path, std::uint64_t cursor)
{
    if (!validPath(path)) return std::unexpected(BrowseError::invalidPath);
    const auto* entries = cachedFolder(path);
    if (!entries) {
        std::string folder(path);
        auto found = source_.children(revision_, folder);
        if (!found) return std::unexpected(BrowseError::folderUnavailable);
        entriesListed_ += found->size();
        folders_.emplace_front(std::move(folder), std::move(*found));
        if (folders_.size() > kFolderCache) folders_.pop_back();
        entries = &folders_.front().second;
    }
    if (cursor > entries->size()) return std::unexpected(BrowseError::cursorPastFolder);
    const auto start = static_cast<std::size_t>(cursor);
    const auto end = start + std::min(kPage, entries->size() - start);
    BrowsePage page;
    page.entries.reserve(end - start);
    for (std::size_t i = start; i < end; ++i)
        page.entries.push_back({(*entries)[i].name, (*entries)[i].folder});
    if (end < entries->size()) page.next = end;
    return page;
}

std::expected<BrowseFile, BrowseError> BrowseSession::file(std::string_view path)
{
    if (path.empty() || !validPath(path)) return std::unexpected(BrowseError::invalidPath);
    const auto slash = path.rfind('/');
    const auto folder = slash == path.npos ? std::string_view{} : path.substr(0, slash);
    const auto name = slash == path.npos ? path : path.substr(slash + 1);
    BrowseFile result;
    result.path = path;
    FileText text;
    if (const auto* entries = cachedFolder(folder)) {
        const auto entry = std::ranges::lower_bound(*entries, name, {}, &app::GitEntry::name);
        if (entry != entries->end() && entry->name == name && !entry->folder) {
            ++oidReads_;
            text = source_.blob(entry->oid);
        }
    } else {
        ++pathReads_;
        auto batch = source_.read({{revision_, result.path}});
        text = std::move(batch.front());
    }
    result.bytes = text.text.size();
    if (text.presence != Presence::present) return result;
    if (result.bytes > kMaxText) {
        result.status = BrowseFileStatus::oversized;
    } else if (text.text.contains('\0') || !simdjson::validate_utf8(text.text)) {
        result.status = BrowseFileStatus::binary;
    } else {
        result.status = BrowseFileStatus::text;
        result.text = std::move(text.text);
        BlockIndex index;
        index.update(result.path, result.text);
        const auto blocks = index.blocks(result.path);
        result.blocks.reserve(blocks.size());
        for (const Block* block : blocks)
            result.blocks.push_back({block->id, std::string(block->name), std::string(block->signature), block->first, block->last});
        if (defaultLanguages().detect(result.path) == "cmake") {
            const auto outline = defaultLanguages().outline(result.path, result.text, OutlineDetail::foldTargets);
            const auto appendCommands = [&](const auto& self, const std::vector<OutlineNode>& nodes) -> void {
                for (const auto& node : nodes) {
                    if (node.kind == "command") result.blocks.push_back({{}, node.name, node.signature, node.first, node.last});
                    self(self, node.children);
                }
            };
            appendCommands(appendCommands, outline.nodes);
            std::ranges::stable_sort(result.blocks, {}, &BrowseBlock::first);
        }
    }
    return result;
}

BrowseStats BrowseSession::stats() const
{
    return {source_.commands().size(), oidReads_, pathReads_, entriesListed_};
}

}  // namespace sub0canvas::io
