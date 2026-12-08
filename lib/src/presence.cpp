#include "sub0canvas/presence.hpp"

#include <algorithm>

namespace sub0canvas {

Instant PresenceTable::put(const std::string& session, PresenceEntry entry, Instant ttl, Instant now)
{
    entry.expires = now + std::clamp<Instant>(ttl, 1, kMaxTtl);
    const Instant until = entry.expires;
    entries_.insert_or_assign(session, std::move(entry));
    return until;
}

void PresenceTable::withdraw(const std::string& session) { entries_.erase(session); }

std::vector<PresenceEntry> PresenceTable::others(const std::string& session, Instant now)
{
    std::erase_if(entries_, [&](const auto& held) { return held.second.expires <= now; });
    std::vector<PresenceEntry> out;
    for (const auto& [by, entry] : entries_)
        if (by != session) out.push_back(entry);
    return out;
}

std::vector<Peer> PresenceTable::peers(const ViewRecord& view) const
{
    const Instant now = clock_ ? clock_() : 0;
    std::vector<Peer> out;
    for (const auto& [by, entry] : entries_) {
        const auto& paths = view.scope.paths;
        if (by == view.session || entry.expires <= now) continue;
        if (!paths.empty() && std::ranges::none_of(paths, [&](const std::string& prefix) { return entry.path.starts_with(prefix); })) continue;
        out.push_back({entry.actor, entry.path, entry.from, entry.to});
    }
    return out;
}

}  // namespace sub0canvas
