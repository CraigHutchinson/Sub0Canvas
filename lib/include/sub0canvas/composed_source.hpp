#pragma once
/// @file composed_source.hpp
/// Document sources made of other sources (docs/FOLDING.md 11.10): several mounted side by side as one tree, and one with pending edits over it. Both are
/// ordinary `DocumentSource`s, so a view, a fold or a read over them is the same as over a repository.

#include "sub0canvas/source.hpp"

#include <algorithm>
#include <expected>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sub0canvas {

/// Several sources as one tree. Each mount shows its source, at its own pinned revision, under `prefix` ("" or a directory ending in `/`). The longest
/// prefix that fits a path owns it, so a mount hides what an outer one holds beneath its prefix. The whole is one revision: the pins never move under it.
class CompositeSource final : public DocumentSource
{
public:
    struct Mount
    {
        std::string prefix;
        const DocumentSource* source = nullptr;   ///< borrowed: it must outlive the composite
        std::string revision = kWorktreeRevision;
    };

    [[nodiscard]] static std::expected<CompositeSource, std::string> make(std::vector<Mount> mounts, std::string revision = kWorktreeRevision)
    {
        std::set<std::string_view> prefixes;
        for (const Mount& m : mounts) {
            if (!m.source) return std::unexpected("mount '" + m.prefix + "' has no source");
            if (!m.prefix.empty() && (m.prefix.back() != '/' || m.prefix.front() == '/'))
                return std::unexpected("mount prefix '" + m.prefix + "' must be a relative directory ending in '/'");
            if (!prefixes.insert(m.prefix).second) return std::unexpected("two mounts at '" + m.prefix + "'");
        }
        return CompositeSource(std::move(mounts), std::move(revision));
    }

    [[nodiscard]] History history(const std::string& to, const Scope& scope, std::size_t) const override
    {
        return singleRevisionHistory(to, list(to, scope));
    }
    [[nodiscard]] std::optional<std::vector<PathChange>> changes(const std::string&, const std::string&) const override { return std::nullopt; }

    [[nodiscard]] std::vector<FileText> read(const std::vector<FileRef>& refs) const override
    {
        std::vector<FileText> out(refs.size(), FileText::unknown());
        std::vector<std::vector<FileRef>> asked(mounts_.size());   // one batch per mount
        std::vector<std::vector<std::size_t>> answers(mounts_.size());
        for (std::size_t i = 0; i < refs.size(); ++i) {
            if (refs[i].revision != revision_) continue;
            const auto at = owner(refs[i].path);
            if (!at) {
                out[i] = FileText::missing();
                continue;
            }
            const Mount& m = mounts_[*at];
            asked[*at].push_back({m.revision, refs[i].path.substr(m.prefix.size())});
            answers[*at].push_back(i);
        }
        for (std::size_t at = 0; at < mounts_.size(); ++at) {
            if (asked[at].empty()) continue;
            auto texts = mounts_[at].source->read(asked[at]);
            for (std::size_t k = 0; k < answers[at].size() && k < texts.size(); ++k) out[answers[at][k]] = std::move(texts[k]);
        }
        return out;
    }

    /// Unknown when any mount the scope reaches cannot list its tree: a view that silently lacked a mount would read as a smaller project.
    [[nodiscard]] Listing list(const std::string& revision, const Scope& scope) const override
    {
        Listing out;
        if (revision != revision_) return out;
        for (std::size_t at = 0; at < mounts_.size(); ++at) {
            const Mount& m = mounts_[at];
            const auto local = within(scope, m.prefix);
            if (!local) continue;
            const Listing part = m.source->list(m.revision, *local);
            if (!part.known) return {};
            for (const std::string& path : part.paths) {
                std::string full = m.prefix + path;
                if (owner(full) == at && inScope(scope, full)) out.paths.push_back(std::move(full));
            }
            for (const auto& [path, note] : part.notes)
                if (std::string full = m.prefix + path; owner(full) == at && inScope(scope, full)) out.notes.emplace(std::move(full), note);
        }
        std::ranges::sort(out.paths);
        out.known = true;
        return out;
    }
    [[nodiscard]] std::optional<std::string> resolve(const std::string& name) const override
    {
        return name == revision_ ? std::optional<std::string>(revision_) : std::nullopt;
    }

private:
    CompositeSource(std::vector<Mount> mounts, std::string revision) : mounts_(std::move(mounts)), revision_(std::move(revision)) {}

    [[nodiscard]] std::optional<std::size_t> owner(std::string_view path) const
    {
        std::optional<std::size_t> best;
        for (std::size_t at = 0; at < mounts_.size(); ++at)
            if (path.starts_with(mounts_[at].prefix) && (!best || mounts_[at].prefix.size() > mounts_[*best].prefix.size())) best = at;
        return best;
    }

    /// The part of `scope` inside the mount at `prefix`, in the mount's own paths; nullopt when the scope does not reach the mount.
    [[nodiscard]] static std::optional<Scope> within(const Scope& scope, std::string_view prefix)
    {
        if (scope.empty()) return Scope{};
        Scope local;
        for (const std::string& entry : scope) {
            const Scope one{entry};
            if (inScope(one, prefix.empty() ? std::string_view{} : prefix.substr(0, prefix.size() - 1))) return Scope{};   // the whole mount
            if (std::string_view(entry).starts_with(prefix)) {
                if (entry.size() == prefix.size()) return Scope{};
                local.push_back(entry.substr(prefix.size()));
            }
        }
        if (local.empty()) return std::nullopt;
        return local;
    }

    std::vector<Mount> mounts_;
    std::string revision_;
};

/// A source with pending edits over it: what an attempt sees before its work lands. An edit with no text is a deletion.
class EditedSource final : public DocumentSource
{
public:
    using Edits = std::map<std::string, std::optional<std::string>>;

    /// `base` is borrowed and pinned at `baseRevision`; the edits are held.
    EditedSource(const DocumentSource& base, std::string baseRevision, Edits edits, std::string revision = kWorktreeRevision)
        : base_(base), baseRevision_(std::move(baseRevision)), edits_(std::move(edits)), revision_(std::move(revision))
    {}
    EditedSource(const DocumentSource&&, std::string, Edits, std::string = kWorktreeRevision) = delete;   // a temporary cannot outlive the source

    [[nodiscard]] History history(const std::string& to, const Scope& scope, std::size_t) const override
    {
        return singleRevisionHistory(to, list(to, scope));
    }
    [[nodiscard]] std::optional<std::vector<PathChange>> changes(const std::string&, const std::string&) const override { return std::nullopt; }

    [[nodiscard]] std::vector<FileText> read(const std::vector<FileRef>& refs) const override
    {
        std::vector<FileText> out(refs.size(), FileText::unknown());
        std::vector<FileRef> asked;
        std::vector<std::size_t> answers;
        for (std::size_t i = 0; i < refs.size(); ++i) {
            if (refs[i].revision != revision_) continue;
            if (const auto at = edits_.find(refs[i].path); at != edits_.end()) {
                out[i] = at->second ? FileText::known(*at->second) : FileText::missing();
                continue;
            }
            asked.push_back({baseRevision_, refs[i].path});
            answers.push_back(i);
        }
        if (asked.empty()) return out;
        auto texts = base_.read(asked);
        for (std::size_t k = 0; k < answers.size() && k < texts.size(); ++k) out[answers[k]] = std::move(texts[k]);
        return out;
    }
    [[nodiscard]] Listing list(const std::string& revision, const Scope& scope) const override
    {
        if (revision != revision_) return {};
        Listing out = base_.list(baseRevision_, scope);
        if (!out.known) return out;
        std::set<std::string> paths(out.paths.begin(), out.paths.end());
        for (const auto& [path, text] : edits_) {
            if (!text) paths.erase(path);
            else if (inScope(scope, path)) paths.insert(path);
        }
        out.paths.assign(paths.begin(), paths.end());
        return out;
    }
    [[nodiscard]] std::optional<std::string> resolve(const std::string& name) const override
    {
        return name == revision_ ? std::optional<std::string>(revision_) : std::nullopt;
    }

private:
    const DocumentSource& base_;
    std::string baseRevision_;
    Edits edits_;
    std::string revision_;
};

}  // namespace sub0canvas
