#pragma once
/// @file markers.hpp
/// Region markers written in a file's own comments, laid over its outline (docs/FOLDING.md section 12).

#include "sub0canvas/blocks.hpp"

#include <string_view>

namespace sub0canvas {

/// Explicit regions (R-BLK-3; docs/clean/block-discovery/spec.md section 6): `// #region <name>` ... `// #endregion`, on lines of their own, become nodes of kind `region`, nested
/// as written, with the outline's other nodes as children of the innermost one that holds them whole. Off unless asked: a provider's outline is unchanged.
/// A marker left open, one that closes nothing, or a block cut by a marker sets `markerPartial`. A marker inside a block is left to the block.
[[nodiscard]] Outline nestInMarkerRegions(Outline outline, std::string_view text, std::string_view path = {});

/// The default provider and marker projection a file uses for views and claims.
[[nodiscard]] Outline markerOutline(std::string_view path, std::string_view text);

}  // namespace sub0canvas
