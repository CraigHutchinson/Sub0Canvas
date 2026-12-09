#pragma once

#include "sub0canvas/outline.hpp"
#include "sub0canvas/source.hpp"

#include <cstddef>
#include <expected>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace sub0canvas::app {
class FileSystemSource;
class GitSource;
class WorktreeTip;
}  // namespace sub0canvas::app

namespace sub0canvas::io {

inline constexpr std::size_t kMaxFoldToolRequestBytes = 1024 * 1024;

[[nodiscard]] std::optional<FoldLevel> parseFoldLevel(std::string_view name);
[[nodiscard]] std::optional<FoldTextFormat> parseFoldTextFormat(std::string_view name);
[[nodiscard]] std::optional<FoldLineNumbers> parseFoldLineNumbers(std::string_view name);
[[nodiscard]] FoldRequest foldSetting(const FileRef& file, std::string_view target, FoldLevel level);

/// One setting of a project fold by its address: a folder (`src/`, `./`; `src/*` its children, `src/**` its subtree), a file, or a target in a file
/// (`src/a.cpp#Parser::term`, `src/a.cpp#*`).
[[nodiscard]] FoldRequest foldTreeSetting(const std::string& revision, std::string_view target, FoldLevel level);

/// A source as a project fold shows it: a file that is binary or over `maxBytes` answers unknown, so it is named and never printed, and a file over the
/// limit is not read. Borrows the source.
class ShownSource final : public DocumentSource
{
public:
    ShownSource(const app::GitSource& commit, std::size_t maxBytes);
    ShownSource(const app::WorktreeTip& tip, std::size_t maxBytes);
    ShownSource(const app::FileSystemSource& directory, std::size_t maxBytes);

    [[nodiscard]] History history(const std::string& to, const Scope& scope, std::size_t limit) const override;
    [[nodiscard]] std::optional<std::vector<PathChange>> changes(const std::string& parent, const std::string& revision) const override;
    [[nodiscard]] std::vector<FileText> read(const std::vector<FileRef>& refs) const override;
    [[nodiscard]] Listing list(const std::string& revision, const Scope& scope) const override;
    [[nodiscard]] std::optional<std::string> resolve(const std::string& name) const override;

private:
    const DocumentSource& source_;
    std::size_t maxBytes_;
    std::function<FileText(const FileRef&, std::size_t)> bounded_;
};

/// Render a single supplied document, or the documents of a request, with the Canvas fold planner. Reads and writes no files.
[[nodiscard]] std::expected<std::string, std::string> foldToolJson(std::string_view request);

/// The same request shape over a repository's own tree: `root`, `level`, `requests`, `budget` and no `documents`. `source` is listed at `revision` and only
/// the files the view shows are read. Its `rendered` text is what `sub0canvas fold` prints for the same settings.
[[nodiscard]] std::expected<std::string, std::string> foldTreeToolJson(const DocumentSource& source, const std::string& revision, std::string_view request);

}  // namespace sub0canvas::io
