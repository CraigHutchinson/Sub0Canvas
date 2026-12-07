#pragma once
/// @file review_commands.hpp
/// `review-1` (docs/AGENT_REVIEW.md sections 2 and 3, R-AUTH-1 to R-AUTH-5): the commands an agent or a person takes part in a review round with, as a pure
/// function from a JSON request to a JSON response over a `Store`. The command line now and `serve` later run this code. The envelope is the shared one
/// (Sub0Fabric docs/CONTRACTS.md section 7). No I/O, no clock, no environment: the store's options carry the writer, the sink and the clock.
///
/// Operations: `subscribe`, `unsubscribe`, `comment`, `reply`, `state`, `acknowledge` (they may add events), `inbox` and `list` (they never do).
/// A request that is refused adds no event.

#include "sub0canvas/inbox.hpp"
#include "sub0canvas/resolver.hpp"
#include "sub0canvas/store.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace sub0canvas {

inline constexpr std::string_view kReviewSchema = "review-1";
/// The layer and the two kinds of an authored item.
inline constexpr std::string_view kReviewLayer = "review", kCommentKind = "comment", kReplyKind = "reply", kRepliesTo = "repliesTo";

/// The bounds, as data (AGENTS.md, the three axes). An unknown request member is refused, not ignored (clause E5 leaves that to the protocol): a command that
/// changes the log must not drop a member the sender meant something by.
struct ReviewPolicy
{
    std::size_t defaultItems = 20, maxItems = 100;   ///< one page of `inbox` or `list`
    std::size_t maxSummaryLines = 100;
    std::size_t maxBodyBytes = std::size_t{32} << 10;
    std::size_t maxRequestBytes = std::size_t{64} << 10;
};

/// Where an anchor is now, in the source the host reads; nullopt when the host cannot say (no history, a missing object).
using AnchorPlacer = std::function<std::optional<Resolution>(const SourceAnchor&)>;

/// True when `request` names an operation that may add events: what a host takes its writer's lock for. False for a read, and for a request it cannot parse.
[[nodiscard]] bool reviewMayWrite(std::string_view request);

class ReviewCommands
{
public:
    /// Acts as `actor` (`person/<name>`, `agent/<name>`) over `store`, whose options name the writer and where new events go. The store's registry must have
    /// the subscription reducers (`registerSubscriptionReducers`). Borrows the store.
    ReviewCommands(Store& store, std::string actor, ReviewPolicy policy = {}) : store_(store), reader_(store), actor_(std::move(actor)), policy_(policy) {}

    /// With a placer, `inbox` and `list` report an anchored item where its text is now: `at` and the summary line move with it (`text gone` is said when
    /// nothing of it is left, and the made line stands), and a detailed item adds the resolution as `placement`. The `anchor` itself never changes.
    void placeWith(AnchorPlacer placer) { placer_ = std::move(placer); }

    /// The response to one request. Every failure is a structured error response.
    [[nodiscard]] std::string handle(std::string_view request);

private:
    Store& store_;
    InboxReader reader_;
    std::string actor_;
    ReviewPolicy policy_;
    AnchorPlacer placer_;
};

}  // namespace sub0canvas
