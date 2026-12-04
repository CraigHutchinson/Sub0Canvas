#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas {

/// A syntactic CPM call. Dynamic or shorthand arguments may leave name and requestedRef empty.
struct CpmDeclaration
{
    std::string name, requestedRef;
    int first, last;
};

/// Scan CMake source for complete CPMAddPackage calls, retaining their file-local ranges.
/// This reads syntax only. A configure-time inventory supplies any resolution evidence.
[[nodiscard]] std::vector<CpmDeclaration> cmakeCpmDeclarations(std::string_view text);

}  // namespace sub0canvas
