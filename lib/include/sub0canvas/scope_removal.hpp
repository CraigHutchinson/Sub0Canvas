#pragma once
/// @file scope_removal.hpp
/// Planning the removal of a scope's segments, and the record that says it happened (docs/sessions/capture-and-lifetime.md, L5, L6, L7 and CL3). Pure: the
/// caller reads the segments and deletes them (`app/scope_dir.hpp` over a directory). The rule: removal must not change what is kept. A checkpoint taken over
/// removed and kept events together is not valid after the removal: replay the kept segments instead.

#include "sub0canvas/claims.hpp"
#include "sub0canvas/event.hpp"
#include "sub0canvas/store.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas {

/// One writer's segment of a scope to be removed.
struct ScopeSegment
{
    std::string name;          ///< where the caller keeps it (a path under its root)
    std::string scope;         ///< the scope its header states
    bool sealed = false;
    std::uint64_t bytes = 0;
    std::vector<Event> events;
};

struct RemovalPlan
{
    std::string scope;
    std::vector<ScopeSegment> segments;   ///< what would go, without their events
    std::uint64_t events = 0, bytes = 0;
    std::vector<std::string> refusals;    ///< why not; empty: allowed
    [[nodiscard]] bool allowed() const { return refusals.empty(); }
};

/// The scope that holds `scope`: all but its last `/` part; empty for a root.
[[nodiscard]] std::string parentScope(std::string_view scope);

/// What removing `scope` (whose segments, nested scopes included, are `removed`) would take, given every `kept` event, and what refuses it at `now`: a live
/// claim by a writer of the scope; a subject (or claimed item) that both the scope and the kept events use; a kept item linking into the scope.
[[nodiscard]] RemovalPlan planScopeRemoval(std::string_view scope, std::span<const ScopeSegment> removed, std::span<const Event> kept, Instant now,
                                           const ClaimPolicy& policy = ClaimPolicy::standard());

/// The payload of the `scope.removed@1` event (its subject is the scope) that the parent scope records.
[[nodiscard]] std::string scopeRemovedPayload(const RemovalPlan& plan, std::string_view reason);

/// Registers the reducer of `scope.removed@1`; false when the kind already has one.
[[nodiscard]] bool registerScopeReducers(ReducerRegistry& registry);

struct RemovedScope
{
    std::string scope, reason;
    std::uint64_t events = 0, bytes = 0;
    Stamp at;
};

/// The removals a store has folded, in merge order: what a reader shows as "removed" rather than "missing".
[[nodiscard]] std::vector<RemovedScope> removedScopes(const Store& store);

}  // namespace sub0canvas
