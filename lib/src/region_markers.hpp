#pragma once

#include <string_view>

namespace sub0canvas::detail {

/// Whether some line of `text` may write a region marker: true for every text that writes one, in any language's form, and for a few that do not
/// (markers.cpp). Only then does it matter which lines are quoted.
[[nodiscard]] bool writesRegionMarker(std::string_view text);

}  // namespace sub0canvas::detail
