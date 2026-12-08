#pragma once
// `saved-view-1` (docs/VIEWS.md section 9): the saved-view catalog of one bare git repository of its own. A publication for everyone goes to its shared
// refs, one with named readers to the never-pushed ones. One request in, one response out; every request names its actor to this function, and each reading
// checks that actor's access again.

#include <string>
#include <string_view>

namespace sub0canvas::io {

inline constexpr std::string_view kCatalogSchema = "saved-view-1";

/// Answers `request` as `actor` over the catalog in `directory`, made at its first publication. Throws the protocol's refusal.
[[nodiscard]] std::string catalogRequest(const std::string& directory, const std::string& actor, std::string_view request);

}  // namespace sub0canvas::io
