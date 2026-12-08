#pragma once
// `review-1` against a repository's git-ref log (docs/AGENT_REVIEW.md): what the command line and `serve` both do with one request.
#include "sub0canvas/claims.hpp"   // Instant

#include "sub0canvas/claims.hpp"

#include <expected>
#include <functional>
#include <vector>
#include <string>
#include <string_view>

namespace sub0canvas::app {

struct ReviewHost
{
    std::string repo{};
    std::string document{};   ///< the log's name; empty: the repository's default
    std::string actor{};      ///< who the request is from: `person/<name>` or `agent/<name>`
    bool local = false;       ///< keep what the request writes in the private store
    std::function<Instant()> clock{};   ///< seconds since 1970; empty: the system's
};

/// The response to one request. A request that may add events takes the writer's lock; anchors are placed in the working tree (`HEAD` where there is
/// none); a reading request writes nothing. The error: the log could not be read or written.
[[nodiscard]] std::expected<std::string, std::string> reviewRequest(const ReviewHost& host, std::string_view request);

/// Line `line` of the committed, unchanged file `path` as the `anchor` object of a request, or why it cannot be one: an anchor names a commit.
[[nodiscard]] std::expected<std::string, std::string> lineAnchor(const std::string& repo, const std::string& path, int line);

/// The claims of the review log that are live at `now`.
[[nodiscard]] std::expected<std::vector<Claim>, std::string> liveClaimsOf(const ReviewHost& host, Instant now);

}  // namespace sub0canvas::app
