#pragma once
// A layer item and its anchors as JSON: the part of the projection (projection.hpp) that needs only the layer data. Internal: simdjson stays out of public headers.
#include "json_util.hpp"
#include "sub0canvas/layer.hpp"

#include <string_view>

namespace sub0canvas::projection {

/// The format's name for how sure an anchor is.
[[nodiscard]] std::string_view confidenceName(Anchor::Confidence confidence);
/// The anchor confidence named by `name`, defaulting to `none` for unknown values.
[[nodiscard]] Anchor::Confidence parseConfidence(std::string_view name);
/// The members of a layer item, into the caller's open object: `id` (the key), `number` (its place in its layer), `kind`, `title`, `detail`, `anchors[]`. A caller may append its own (state, tags).
void writeLayerItemMembers(json::Writer& w, const LayerItem& item, int number);

}  // namespace sub0canvas::projection
