#pragma once
/// @file layer_cut.hpp
/// The layers one store contributes, as JSON text, for a reader who sees what a second store allows: how a scope's own items are shown under the
/// visibility of the whole document (docs/QUERY.md).

#include "sub0canvas/store.hpp"

#include <cstddef>
#include <expected>
#include <functional>
#include <optional>
#include <span>
#include <string>

namespace sub0canvas {

/// Where an item's source anchor stands in the source being shown, as the JSON value to write for it, or nullopt (written as null).
using AnchorPlacement = std::function<std::optional<std::string>(const DocumentAnchor&)>;

/// `{layer: [item, ...]}` for the layers of `owned`, items numbered by their place in `owned`'s layer. An item is left out when `owned` or `authority`
/// hides it, and a link unless both ends are in `owned` and visible. An item with source anchors also carries `sourcePlacements`, one value of `place`
/// for each; `place` is not called otherwise. An error when the text would pass `maxBytes`.
[[nodiscard]] std::expected<std::string, std::string> scopedLayersJson(const Store& owned, const Store& authority,
    std::span<const std::string> hiddenPrefixes, std::size_t maxBytes, const AnchorPlacement& place);

}  // namespace sub0canvas
