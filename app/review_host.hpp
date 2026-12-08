#pragma once
// `review-1` against a repository's git-ref log (docs/AGENT_REVIEW.md): what the command line and `serve` both do with one request.
#include "sub0canvas/claims.hpp"   // Instant

#include "sub0canvas/claims.hpp"

#include <expected>
#include <functional>
#include <memory>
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

/// The live claims of a review log, for a caller that asks again and again: it keeps what it has read and reads only what is new, so a question costs the
/// same however long the log is. A log that no longer continues what was read (a stream rewritten or removed) is read afresh. The document's name is
/// settled at the first question. Call it from one thread at a time.
class ClaimReader
{
public:
    explicit ClaimReader(ReviewHost host);
    ClaimReader(ClaimReader&&) noexcept;
    ClaimReader& operator=(ClaimReader&&) noexcept;
    ~ClaimReader();

    /// The claims that are live at `now`, those on hidden items left out, or why the log could not be read.
    [[nodiscard]] std::expected<std::vector<Claim>, std::string> live(Instant now);

private:
    struct Read;   ///< the open document and the store of its events
    ReviewHost host_;
    std::unique_ptr<Read> read_;
};

}  // namespace sub0canvas::app
