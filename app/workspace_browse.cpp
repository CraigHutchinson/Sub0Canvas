#include "workspace_browse.hpp"

#include <format>

namespace sub0canvas::io {
namespace {

using Rows = std::vector<WorkspaceRow>;

void appendFile(Rows& rows, std::size_t at, BrowseSession& source, const WorkspaceOpen& open)
{
    const auto location = rows[at].id.location;
    if (!open.files.contains(location)) return;
    auto file = source.file(location.path);
    if (!file) {
        rows[at].unavailable = true;
        return;
    }
    rows[at].fileStatus = file->status;
    rows[at].text = std::move(file->text);
    const auto revision = rows[at].revision;
    for (const auto& block : file->blocks)
        rows.push_back({{WorkspaceRowKind::block, location, block.name, block.first, block.last}, at, block.name, revision});
}

void appendFolder(Rows& rows, std::size_t at, BrowseSession& source, const WorkspaceOpen& open)
{
    const auto location = rows[at].id.location;
    const auto requested = open.folders.find(location);
    if (requested == open.folders.end()) return;
    auto page = source.tree(location.path, requested->second);
    if (!page) {
        rows[at].unavailable = true;
        return;
    }
    rows[at].next = page->next;
    const auto revision = rows[at].revision;
    const auto append = [&](const BrowseEntry& entry) {
        const auto kind = entry.folder ? WorkspaceRowKind::folder : WorkspaceRowKind::file;
        const std::size_t child = rows.size();
        const auto path = location.path.empty() ? entry.name : location.path + "/" + entry.name;
        rows.push_back({{kind, {location.mount, path}}, at, entry.name, revision});
        if (entry.folder) appendFolder(rows, child, source, open);
        else appendFile(rows, child, source, open);
    };
    for (const auto& entry : page->entries) if (entry.folder) append(entry);
    for (const auto& entry : page->entries) if (!entry.folder) append(entry);
}

}  // namespace

std::expected<std::vector<WorkspaceRow>, std::string_view> browseWorkspace(std::span<const WorkspaceRoot> roots, const WorkspaceOpen& open)
{
    std::set<std::string_view> rootIds;
    std::set<WorkspaceMountId> visible;
    for (const auto& root : roots) {
        if (root.id.empty() || !rootIds.insert(root.id).second) return std::unexpected("ambiguous workspace ID");
        for (const auto& mount : root.mounts) {
            if (mount.id.empty() || !visible.insert({root.id, mount.id}).second) return std::unexpected("ambiguous mount ID");
            if (mount.repository.empty()) return std::unexpected("missing repository identity");
        }
    }

    Rows rows;
    for (const auto& root : roots) {
        const std::size_t rootAt = rows.size();
        rows.push_back({{WorkspaceRowKind::workspace, {{root.id, {}}, {}}}, {}, root.label, {}});
        for (const auto& mount : root.mounts) {
            const WorkspaceMountId id{root.id, mount.id};
            const std::size_t mountAt = rows.size();
            rows.push_back({{WorkspaceRowKind::mount, {id, {}}}, rootAt, mount.label, mount.revision});
            rows[mountAt].repository = mount.repository;
            if (open.folders.contains({id, {}})) {
                for (auto link : mount.dependencies) {
                    if (link.target && !visible.contains(*link.target)) {
                        link.target.reset();
                        link.localOverride = false;
                    }
                    const auto key = std::format("{}:{}:{}:{}", link.declarationPath.size(), link.declarationPath, link.first, link.name);
                    rows.push_back({{WorkspaceRowKind::dependency, {id, {}}, key}, mountAt, link.name.empty() ? "CPMAddPackage" : link.name, mount.revision, std::move(link)});
                }
                if (!mount.source || mount.revision.empty() || mount.source->revision() != mount.revision) {
                    rows[mountAt].unavailable = true;
                } else {
                    appendFolder(rows, mountAt, *mount.source, open);
                }
            }
        }
    }
    return rows;
}

std::expected<WorkspacePath, std::vector<WorkspacePath>> resolveWorkspaceFile(std::span<const WorkspaceRow> rows, std::string_view relativePath)
{
    std::vector<WorkspacePath> files;
    for (const auto& row : rows)
        if (row.id.kind == WorkspaceRowKind::file && row.id.location.path == relativePath) files.push_back(row.id.location);
    if (files.size() == 1) return std::move(files.front());
    return std::unexpected(std::move(files));
}

}  // namespace sub0canvas::io
