#pragma once
// The catalog of saved views and models (docs/VIEWS.md section 9): definitions are immutable revisions, a head is the published revision of a stable id,
// and one `view.catalog@1` event is both the commit and the notification of a publication. The writer of the event owns what it publishes: only they
// change that head, and they say who else may read it. Everything folds from the log; a reading checks access again. Pure: no I/O.
#include "sub0canvas/frontier.hpp"
#include "sub0canvas/store.hpp"

#include <cstdint>
#include <expected>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas {

inline constexpr std::string_view kViewCatalogKind = "view.catalog@1";

/// Bounds of the catalog, data.
struct CatalogLimits
{
    std::size_t definitionBytes = 24 * 1024;
    std::size_t publications = 2048;      ///< events in one catalog
    std::size_t packageDefinitions = 64;  ///< dependencies one publication installs
    std::size_t dependencies = 128;       ///< definitions one expression may reach
    int referenceDepth = 32;
};

/// A refusal: `bad-request`, `not-found` (also: not yours to read), `stale-head`, `too-large`.
struct CatalogRefusal
{
    std::string code, message;
};

/// One immutable revision. `json` is its canonical form (keys sorted) with `revision`, the content id of the canonical form without it.
struct CatalogDefinition
{
    std::string id, kind, name, revision, json;
    std::vector<std::string> tags;
};

/// `[a-z0-9][a-z0-9_-]{0,79}`: an id of a view, a tag or a reader.
[[nodiscard]] bool validCatalogId(std::string_view id);

/// Reads and checks one `canvas-view-1` definition, with `parent` as its parent revision; without one given, the parent the input names.
[[nodiscard]] std::expected<CatalogDefinition, CatalogRefusal> catalogDefinition(std::string_view json, const std::optional<std::optional<std::string>>& parent = {},
                                                                               const CatalogLimits& limits = {});

struct CatalogHead
{
    std::optional<std::string> revision;   ///< empty: withdrawn
    std::optional<std::vector<std::string>> readers;   ///< empty: everyone
    std::string owner;
    std::string resource;                  ///< `view` or `model`
};

/// What one publication did to one id.
struct CatalogChange
{
    WriterId writer;
    std::uint64_t lamport = 0;
    std::string previous, revision;   ///< empty: none
    std::optional<std::vector<std::string>> readers{};   ///< who it published to, besides the writer; empty: everyone
};

/// What the reducer folds.
struct ViewCatalogState
{
    std::map<std::string, CatalogDefinition, std::less<>> records;              ///< by revision
    std::map<std::string, CatalogHead, std::less<>> heads;                      ///< by id
    std::map<std::string, std::vector<CatalogChange>, std::less<>> changes;     ///< by id, in merge order
    std::size_t publications = 0;
};

/// Registers the reducer of `view.catalog@1`; false when the kind already has one. A publication made against a head that was no longer current, or of
/// another writer's id, changes nothing: of two replicas that published at once, the earlier in merge order stands. A head this replica never saw (a
/// restricted publication stays with its clone) is no reason to refuse the owner's next one. It takes only definitions of its own id and of the ids it
/// installs that have no head.
[[nodiscard]] bool registerViewCatalogReducers(ReducerRegistry& registry);

/// Whether `actor` may read `id` now. Who may read an id reads all its revisions.
[[nodiscard]] bool mayRead(const ViewCatalogState& state, std::string_view id, std::string_view actor);

/// Whether any publication of `id` was ever for `actor`: only such a reader is told that it is gone.
[[nodiscard]] bool couldRead(const ViewCatalogState& state, std::string_view id, std::string_view actor);

/// What `actor` has seen of the catalog: the publications made to them, or that took from them what they could read. It says nothing of the others.
[[nodiscard]] Frontier catalogFrontier(const ViewCatalogState& state, std::string_view actor);

/// A revision of `id` (empty: its head), for `actor`.
[[nodiscard]] std::expected<const CatalogDefinition*, CatalogRefusal> catalogGet(const ViewCatalogState& state, std::string_view id,
                                                                                std::string_view revision, std::string_view actor);
/// The readable heads, by id, holding `tag` and with `name` in their name (both optional, the name without regard to case).
[[nodiscard]] std::vector<const CatalogDefinition*> catalogList(const ViewCatalogState& state, std::string_view actor, std::string_view tag,
                                                               std::string_view name);

/// One publication asked for.
struct CatalogPublish
{
    std::string id{};
    std::optional<std::string> expected{};   ///< the head the asker saw; empty: there was none
    std::optional<std::string> document{};   ///< the definition; empty: withdraw
    std::vector<std::string> dependencies{};   ///< definitions installed with it, each with its `revision`
    /// Absent: as before (everyone at first). Present and empty: everyone. Otherwise who, besides the owner.
    std::optional<std::optional<std::vector<std::string>>> readers{};
    bool preserveParent = false;   ///< an import: the document keeps its parent and must keep its revision
    bool seed = false;             ///< publish only when the id has never been published
};

struct CatalogPlan
{
    std::string payload;      ///< the `view.catalog@1` payload to append; empty: nothing to append (a seed already there)
    std::string definition;   ///< the published definition's JSON; empty: a withdrawal
    bool restricted = false;  ///< not for everyone
};

/// What publishing `asked` as `actor` would record, or why not. Appends nothing.
[[nodiscard]] std::expected<CatalogPlan, CatalogRefusal> planPublish(const ViewCatalogState& state, std::string_view actor, const CatalogPublish& asked,
                                                                     const CatalogLimits& limits = {});

/// One reference of an expression, and what it stands for: a model reference follows its binding.
struct CatalogReference
{
    std::string id, asked;
    const CatalogDefinition* definition = nullptr;
};

/// Every reference `expressions` reach, through the definitions they reach: each readable by `actor` (or one of `additions`), no cycle, within bounds.
[[nodiscard]] std::expected<std::vector<CatalogReference>, CatalogRefusal> catalogClosure(
    const ViewCatalogState& state, std::string_view actor, const std::vector<std::string>& expressions,
    const std::map<std::string, std::string, std::less<>>& bindings = {}, const std::vector<CatalogDefinition>& additions = {},
    const CatalogLimits& limits = {});

/// What changed for one id since a frontier.
struct CatalogNews
{
    std::string id{};
    bool unavailable = false;   ///< the reader knew it and may not read it now
    std::string resource{}, revision{}, previous{}, publication{};
    bool coalesced = false;     ///< more than one publication: only the last is told, and without `previous`
};

/// The ids of `ids` published since `since`, as far as the reader is concerned. `known`: ids the reader has seen, told as unavailable when they no longer may.
[[nodiscard]] std::vector<CatalogNews> catalogNews(const ViewCatalogState& state, std::string_view actor, const std::set<std::string, std::less<>>& ids,
                                                  const Frontier& since, const std::set<std::string, std::less<>>& known);

}  // namespace sub0canvas
