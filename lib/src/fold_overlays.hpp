#pragma once

#include "sub0canvas/outline.hpp"

namespace sub0canvas::detail {

/// Puts the records of `spec.overlays` over the views, at most `perLine` rows under one line; the rest of a line's are counted.
void placeFoldOverlays(std::vector<FoldFileView>& files, const FoldSpec& spec, std::size_t perLine);

}  // namespace sub0canvas::detail
