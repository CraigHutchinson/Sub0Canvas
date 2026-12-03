#pragma once
/// @file memory_source.hpp
/// Texts held in memory as a document source with one revision (docs/FOLDING.md section 13.1): what a caller with texts in hand, a test or a synthetic
/// project passes where a source is asked for.

#include "sub0canvas/source.hpp"

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace sub0canvas {

/// Borrows `files` (path -> text), which must outlive it. A source of one revision: `history` lists that one, `changes` is unknown (nullopt).
class MemorySource final : public DocumentSource
{
public:
    using Files = std::map<std::string, std::string>;

    explicit MemorySource(const Files& files, std::string revision = kWorktreeRevision) : files_(files), revision_(std::move(revision)) {}
    MemorySource(const Files&&, std::string = kWorktreeRevision) = delete;   // a temporary cannot outlive the source

    [[nodiscard]] History history(const std::string& to, const Scope& scope, std::size_t) const override
    {
        return singleRevisionHistory(to, list(to, scope));
    }
    [[nodiscard]] std::optional<std::vector<PathChange>> changes(const std::string&, const std::string&) const override { return std::nullopt; }
    [[nodiscard]] std::vector<FileText> read(const std::vector<FileRef>& refs) const override
    {
        std::vector<FileText> out;
        out.reserve(refs.size());
        for (const FileRef& r : refs) {
            if (r.revision != revision_) { out.push_back(FileText::unknown()); continue; }
            const auto at = files_.find(r.path);
            out.push_back(at == files_.end() ? FileText::missing() : FileText::known(at->second));
        }
        return out;
    }
    [[nodiscard]] Listing list(const std::string& revision, const Scope& scope) const override
    {
        Listing out;
        if (revision != revision_) return out;
        out.known = true;
        for (const auto& [path, text] : files_)
            if (inScope(scope, path)) out.paths.push_back(path);
        return out;
    }
    [[nodiscard]] std::optional<std::string> resolve(const std::string& name) const override
    {
        return name == revision_ ? std::optional<std::string>(revision_) : std::nullopt;
    }

private:
    const Files& files_;
    std::string revision_;
};

}  // namespace sub0canvas
