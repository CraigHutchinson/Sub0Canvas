#pragma once
// Where others are looking now (VIEWS.md section 7, R-PIN-13): what each session last said, kept in memory for at most 30 seconds and withdrawn with the
// session. Presence is never an event of a log (`isEphemeral`, event.hpp). Pure: the clock is given.
#include "sub0canvas/claims.hpp"
#include "sub0canvas/view.hpp"

#include <map>
#include <string>
#include <vector>

namespace sub0canvas {

/// What one session said of where it is.
struct PresenceEntry
{
    WriterId actor;
    std::string path;
    int from = 0, to = 0;   ///< lines, 1-based and inclusive; 0: the whole file
    Instant expires = 0;    ///< shown until this instant, not at it
};

/// One repository's presence. A session holds one entry: saying again replaces it.
class PresenceTable final : public PresenceProvider
{
public:
    static constexpr Instant kMaxTtl = 30;

    /// `clock` serves `peers(view)`; the other members take the instant.
    explicit PresenceTable(Clock clock = {}) : clock_(std::move(clock)) {}

    /// Keeps `entry` for `ttl` seconds from `now`, clamped to 1..kMaxTtl, and returns when it ends (`entry.expires` is not read).
    Instant put(const std::string& session, PresenceEntry entry, Instant ttl, Instant now);
    void withdraw(const std::string& session);
    /// What other sessions said and has not ended, by session name; drops what has.
    [[nodiscard]] std::vector<PresenceEntry> others(const std::string& session, Instant now);
    /// The entries of other sessions on the files the view selects.
    [[nodiscard]] std::vector<Peer> peers(const ViewRecord& view) const override;

private:
    std::map<std::string, PresenceEntry> entries_;
    Clock clock_;
};

}  // namespace sub0canvas
