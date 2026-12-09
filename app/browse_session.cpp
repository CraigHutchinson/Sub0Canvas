#include "document_config.hpp"
#include "browse_session.hpp"

#include "sub0canvas/outline.hpp"

#include "sub0canvas/blocks.hpp"
#include "sub0canvas/content_id.hpp"
#include "sub0canvas/doc_layers.hpp"
#include <cstdint>
#include <simdjson.h>

#include <algorithm>

namespace sub0canvas::io {
namespace {

constexpr std::size_t kPage = 128;
constexpr std::size_t kFolderCache = 32;

}  // namespace

BrowseSession::BrowseSession(app::GitSource source, std::string revision)
    : source_(std::move(source)), revision_(std::move(revision))
{
}

std::expected<BrowseSession, BrowseError> BrowseSession::open(std::string repo, const std::string& revision, GitAccess access)
{
    app::GitSource source(repo, access);
    if (access == GitAccess::libgit2 && !source.hasNativeAccess()) return std::unexpected(BrowseError::openUnavailable);
    if (revision == kWorktreeRevision) {
        auto tip = app::WorktreeTip::open(repo, access);
        if (!tip) return std::unexpected(BrowseError::openUnavailable);
        BrowseSession session(std::move(source), tip->head());
        session.tip_ = std::move(tip);
        session.readIdentity();
        return session;
    }
    auto resolved = source.resolve(revision);
    if (!resolved) return std::unexpected(BrowseError::openUnavailable);
    BrowseSession session(std::move(source), std::move(*resolved));
    session.readIdentity();
    return session;
}

ShownSource BrowseSession::documents() const
{
    if (tip_) return {*tip_, kMaxFileBytes};
    return {source_, kMaxFileBytes};
}

std::string BrowseSession::documentsRevision() const { return tip_ ? std::string(kWorktreeRevision) : revision_; }

std::string_view BrowseSession::revisionOf(std::string_view path) const
{
    if (tip_ && tip_->changed(path)) return kWorktreeRevision;
    return revision_;
}

bool BrowseSession::refresh(std::string_view path)
{
    if (!tip_) return true;
    folders_.clear();
    const bool read = tip_->refresh(path.empty() || validPath(path) ? path : app::kDocumentConfigPath);
    revision_ = tip_->head();
    readIdentity();
    return read;
}

std::string BrowseSession::textIdOf(std::string_view path, const app::GitEntry& entry) const
{
    return tip_ ? tip_->idOf(path) : entry.oid;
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

BrowseSession::Folder* BrowseSession::cachedFolder(std::string_view path)
{
    const auto it = std::ranges::find(folders_, path, &Folder::path);
    if (it == folders_.end()) return nullptr;
    folders_.splice(folders_.begin(), folders_, it);
    return &folders_.front();
}

std::expected<std::span<const app::GitEntry>, BrowseError> BrowseSession::entries(std::string_view path)
{
    if (!validPath(path)) return std::unexpected(BrowseError::invalidPath);
    auto* folder = cachedFolder(path);
    if (!folder) {
        auto found = tip_ ? tip_->children(std::string(path)) : source_.children(revision_, std::string(path));
        if (!found) return std::unexpected(BrowseError::folderUnavailable);
        entriesListed_ += found->size();
        folders_.emplace_front(std::string(path), std::move(*found));
        if (folders_.size() > kFolderCache) folders_.pop_back();
        folder = &folders_.front();
    }
    return std::span<const app::GitEntry>(folder->entries);
}

std::expected<std::optional<app::GitEntry>, BrowseError> BrowseSession::entry(std::string_view path)
{
    if (path.empty() || !validPath(path)) return std::unexpected(BrowseError::invalidPath);
    if (tip_) return tip_->entry(path);   // asks about this path alone, not every folder above it
    const auto slash = path.rfind('/');
    const auto folder = slash == path.npos ? std::string_view{} : path.substr(0, slash);
    const auto name = path.substr(slash == path.npos ? 0 : slash + 1);
    if (!folder.empty()) {
        const auto parent = entry(folder);
        if (!parent) return parent;
        if (!*parent || !(*parent)->folder) return std::optional<app::GitEntry>{};
    }
    const auto listed = entries(folder);
    if (!listed) return std::unexpected(listed.error());
    const auto found = std::ranges::lower_bound(*listed, name, {}, &app::GitEntry::name);
    if (found == listed->end() || found->name != name) return std::optional<app::GitEntry>{};
    return std::optional<app::GitEntry>{*found};
}

std::expected<BrowsePage, BrowseError> BrowseSession::tree(std::string_view path, std::uint64_t cursor, BrowseOrder order)
{
    if (const auto listed = this->entries(path); !listed) return std::unexpected(listed.error());
    auto* folder = cachedFolder(path);
    const auto& entries = folder->entries;
    if (cursor > entries.size()) return std::unexpected(BrowseError::cursorPastFolder);
    if (order == BrowseOrder::foldersFirst && !folder->folderOrder) {
        // Keep the name-sorted records for file lookup. Partition the directory once before slicing any page.
        auto& ordered = folder->folderOrder.emplace();
        if (!std::ranges::is_partitioned(entries, &app::GitEntry::folder)) {
            ordered.reserve(entries.size());
            for (bool directories : {true, false})
                for (std::size_t i = 0; i < entries.size(); ++i)
                    if (entries[i].folder == directories) ordered.push_back(i);
        }
    }

    const auto start = static_cast<std::size_t>(cursor);
    const auto end = start + std::min(kPage, entries.size() - start);
    const bool indexed = order == BrowseOrder::foldersFirst && !folder->folderOrder->empty();
    BrowsePage page;
    page.entries.reserve(end - start);
    for (std::size_t i = start; i < end; ++i) {
        const auto& entry = entries[indexed ? (*folder->folderOrder)[i] : i];
        page.entries.push_back({entry.name, entry.folder, entry.oid});
    }
    if (end < entries.size()) page.next = end;
    return page;
}

std::expected<BrowseFile, BrowseError> BrowseSession::file(std::string_view path)
{
    if (path.empty() || !validPath(path)) return std::unexpected(BrowseError::invalidPath);
    const auto slash = path.rfind('/');
    const auto folder = slash == path.npos ? std::string_view{} : path.substr(0, slash);
    const auto name = slash == path.npos ? path : path.substr(slash + 1);
    if (tip_) {
        // Only a listed file is read: the directory also holds ignored ones.
        if (const auto listed = entries(folder)) {
            const auto entry = std::ranges::lower_bound(*listed, name, {}, &app::GitEntry::name);
            if (entry != listed->end() && entry->name == name && !entry->folder) return fileAt(path, entry->oid);
        }
    } else if (const auto* cached = cachedFolder(folder)) {
        const auto& entries = cached->entries;
        const auto entry = std::ranges::lower_bound(entries, name, {}, &app::GitEntry::name);
        if (entry != entries.end() && entry->name == name && !entry->folder) {
            ++oidReads_;
            return committed(path, source_.blobWithin(entry->oid, kMaxFileBytes));
        }
    } else {
        ++pathReads_;
        return committed(path, source_.fileWithin({revision_, std::string(path)}, kMaxFileBytes));
    }
    return outlined(path, {});
}

BrowseFile BrowseSession::fileAt(std::string_view path, const std::string& oid)
{
    ++oidReads_;
    if (tip_) {
        const app::FileStat now = tip_->stat(path);
        if (now.presence == Presence::present && now.size > kMaxFileBytes) {   // said without reading it
            BrowseFile result;
            result.path = path;
            result.bytes = static_cast<std::size_t>(now.size);
            result.textId = tip_->idOf(path);
            result.status = BrowseFileStatus::oversized;
            return result;
        }
        return outlined(path, tip_->text(path));
    }
    return committed(path, source_.blobWithin(oid, kMaxFileBytes));   // a committed blob's id is its content id: nothing to hash again
}

BrowseFile BrowseSession::committed(std::string_view path, app::BoundedText read) const
{
    if (read.size <= kMaxFileBytes) return outlined(path, std::move(read.file), read.oid);
    BrowseFile result;   // said without holding it
    result.path = path;
    result.bytes = read.size;
    result.textId = std::move(read.oid);
    result.status = BrowseFileStatus::oversized;
    return result;
}

void BrowseSession::readIdentity()
{
    const std::string path{app::kDocumentConfigPath};
    FileText file;
    if (tip_) file = tip_->text(path);
    else {
        const std::vector<FileRef> wanted{FileRef{revision_, path}};
        auto read = source_.read(wanted);
        if (!read.empty()) file = std::move(read.front());
    }
    identity_ = file.presence == Presence::present ? app::parseDocumentConfig(file.text).identity : IdentityPolicy{};
}

BrowseFile BrowseSession::outlined(std::string_view path, FileText text, std::string_view knownId) const
{
    BrowseFile result;
    result.path = path;
    result.bytes = text.text.size();
    if (text.presence != Presence::present) return result;
    result.textId = knownId.empty() ? contentId(text.text) : std::string(knownId);
    if (result.bytes > kMaxFileBytes) {
        result.status = BrowseFileStatus::oversized;
    } else if (text.text.contains('\0') || !simdjson::validate_utf8(text.text)) {
        result.status = BrowseFileStatus::binary;
    } else {
        result.status = BrowseFileStatus::text;
        result.text = std::move(text.text);
        // Before the index reads the file: the index's outline then takes the tree these were read from.
        const auto targets = defaultLanguages().outline(result.path, result.text, OutlineDetail::foldTargets);
        BlockIndex index;
        index.setBirthRevision(kStartRevision);   // one revision, seen on its own: the ids a replay starting here gives
        static_cast<void>(index.setIdentityPolicy(identity_));
        index.update(result.path, result.text);
        const auto blocks = index.blocks(result.path);
        if (const auto outliner = index.outlinerOf(result.path); outliner && outliner->support != OutlineSupport::tree) {
            result.language = outliner->language;
            result.support = supportName(outliner->support);
        }
        result.blocks.reserve(blocks.size());
        const auto scopes = foldScopes(targets, result.text);
        const auto referenceTo = [&](std::string_view name, int first, int last) {
            return blockReference(result.path, blockTarget(scopes, name, first, last), first, last, revisionOf(result.path));
        };
        for (const Block* block : blocks)
            result.blocks.push_back({block->id, std::string(block->name), std::string(block->signature), block->first, block->last,
                                     referenceTo(index.leafName(block->id), block->first, block->last)});
        if (defaultLanguages().detect(result.path) == "cmake") {
            const auto appendCommands = [&](const auto& self, const std::vector<OutlineNode>& nodes) -> void {
                for (const auto& node : nodes) {
                    if (node.kind == "command" || node.kind == "control") {
                        const auto address = result.path + '\0' + node.qualifiedName + '\0' +
                            std::to_string(node.first) + ':' + std::to_string(node.last);
                        result.blocks.push_back({"fold:" + contentId(address), node.name, node.signature, node.first, node.last,
                                                 referenceTo(node.name, node.first, node.last)});
                    }
                    self(self, node.children);
                }
            };
            appendCommands(appendCommands, targets.nodes);
            std::ranges::stable_sort(result.blocks, {}, &BrowseBlock::first);
        }
    }
    return result;
}

BrowseStats BrowseSession::stats() const
{
    return {source_.asked() + (tip_ ? tip_->commands() : 0), oidReads_, pathReads_, entriesListed_};
}

}  // namespace sub0canvas::io
