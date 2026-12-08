#pragma once
// Durable focus records. Presence is a separate, ephemeral view.
#include "sub0canvas/event.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas {

inline constexpr std::string_view kActivityTouch = "activity.touch@1";

/// The actor whose activity the harness records.
struct ActivityActor
{
    std::string kind, id, role;
};

/// The conversation in which a touch occurred, with an optional Canvas session.
struct ActivityConversation
{
    std::string part, section, session;
    std::int64_t attempt = 0;
};

/// An item or a source location as it was seen. A source range is inclusive and one-based.
struct ActivityTarget
{
    std::string document, path, revision, textId, blockId, item;
    std::int64_t from = 0, to = 0;
    std::string sourceDocument{}, sourceVersion{};  ///< optional provider document ID and content-addressed publication
};

/// A single which-work-did-what record. Capture bodies travel by content identity elsewhere.
struct ActivityTouch
{
    ActivityActor actor;
    ActivityConversation conversation;
    std::string part, section, call, verb, outcome, because, reason;
    std::int64_t attempt = 0;
    std::vector<ActivityTarget> targets;
};

/// A conjunction across fields, with any matching verb. All source or item constraints must match the same target.
struct ActivitySelector
{
    std::string run, writer, part, role, conversation, session, actor, document, path, blockId, item;
    std::optional<std::int64_t> attempt;
    std::optional<std::string> section;
    std::vector<std::string> verbs;
};

/// Encode a validated touch and derive its envelope subject from the first target.
[[nodiscard]] std::expected<Event, std::string> makeActivityEvent(WriterId writer, std::uint64_t lamport, std::string time,
                                                                 const ActivityTouch& touch);
/// Decode a touch of this kind, checking its target and envelope subject.
[[nodiscard]] std::expected<ActivityTouch, std::string> readActivityTouch(const Event& event);
/// Whether the text is a supported touch verb.
[[nodiscard]] bool validActivityVerb(std::string_view verb);

struct ActivityProjection
{
    std::vector<const Event*> latest;
    std::size_t scanned = 0;
    bool truncated = false;
};

/// Newest matching visible touch per attempt and section, in descending merge order. The input is a retained store's ascending merge order.
[[nodiscard]] ActivityProjection latestActivity(std::span<const Event> ordered, const ActivitySelector& selector,
                                                std::size_t maxScan, std::size_t limit,
                                                const std::function<bool(const Event&, const ActivityTouch&)>& visible);

}  // namespace sub0canvas
