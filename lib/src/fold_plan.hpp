#pragma once

#include "sub0canvas/blocks.hpp"
#include "sub0canvas/outline.hpp"

namespace sub0canvas::detail {

/// Plan one file's view from its source text and marker-nested outline.
[[nodiscard]] FoldView planFoldFile(const FileRef& file, const std::string& text, const FoldSpec& spec, Outline outline, FoldStructure* structure = nullptr);

}  // namespace sub0canvas::detail
