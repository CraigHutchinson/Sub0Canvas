#pragma once

#include "sub0canvas/outline.hpp"

#include <cstddef>
#include <expected>
#include <optional>
#include <string>
#include <string_view>

namespace sub0canvas::io {

inline constexpr std::size_t kMaxFoldToolRequestBytes = 1024 * 1024;

[[nodiscard]] std::optional<FoldLevel> parseFoldLevel(std::string_view name);
[[nodiscard]] std::optional<FoldTextFormat> parseFoldTextFormat(std::string_view name);
[[nodiscard]] std::optional<FoldLineNumbers> parseFoldLineNumbers(std::string_view name);
[[nodiscard]] FoldRequest foldSetting(const FileRef& file, std::string_view target, FoldLevel level);

/// Render a single supplied document with the Canvas fold planner. Reads and writes no files.
[[nodiscard]] std::expected<std::string, std::string> foldToolJson(std::string_view request);

}  // namespace sub0canvas::io
