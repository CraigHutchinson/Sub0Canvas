#pragma once
/// @file treesitter.hpp
/// An outline provider that parses with tree-sitter (docs/BLOCK_DISCOVERY.md section 7). Optional: built with SUB0CANVAS_USE_TREE_SITTER (on at top level), and nothing of the
/// library uses it unless a caller registers it (`languages.add("python", treeSitterPythonProvider(), 1)`).

#include "sub0canvas/blocks.hpp"

#include <memory>

namespace sub0canvas {

/// `treesitter-python@1`: Python blocks from the tree-sitter grammar. `blocks` detail is the outermost functions, as `indent@3` gives them; `foldTargets` adds
/// the classes (not the leading comment and import targets `indent@3` also gives). `partial` is set when the text does not parse cleanly; the outline is then
/// recovered piece by piece, so damage in one declaration does not take the others with it.
[[nodiscard]] std::shared_ptr<const OutlineProvider> treeSitterPythonProvider();

}  // namespace sub0canvas
