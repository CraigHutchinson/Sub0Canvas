#pragma once

#include <cstddef>
#include <expected>
#include <string>
#include <string_view>

namespace sub0canvas::io {

inline constexpr std::size_t kMaxFoldToolRequestBytes = 1024 * 1024;

/// Render a single supplied document with the Canvas fold planner. Reads and writes no files.
[[nodiscard]] std::expected<std::string, std::string> foldToolJson(std::string_view request);

}  // namespace sub0canvas::io
