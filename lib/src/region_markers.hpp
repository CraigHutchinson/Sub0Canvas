#pragma once

#include <string_view>

namespace sub0canvas::detail {

/// Whether any line of `text` writes a region marker, in some language's form (markers.cpp). Only then does it matter which lines are quoted.
[[nodiscard]] bool writesRegionMarker(std::string_view text);

}  // namespace sub0canvas::detail
