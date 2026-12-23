#pragma once
// The store core (BACKBONE.md sections 3.1, 3.2, 4; slice B1): items with a source, state, tags, links and open data, held as the fold of an event log.
// Every change is an event; a store is rebuilt by replaying events merged by `(lamport, writer)`, and replay equals the live store byte for byte in its
// snapshot (R-BB-1). Pure: time and persistence come in through `StoreOptions` (R-BB-7). New event kinds are added by registering a reducer in a
// `ReducerRegistry`, in a file of their own (B2: subscriptions, B3: claims and notes); this header and store.cpp are not edited for them.
#include "sub0canvas/layer.hpp"
#include "sub0canvas/event.hpp"
#include "sub0canvas/frontier.hpp"
#include "sub0canvas/link_policy.hpp"
#include "sub0canvas/source_anchor.hpp"

#include <any>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <typeindex>
#include <unordered_map>
#include <vector>

namespace sub0canvas {

/// The lifecycle of an item (R-BB-3). `orphaned` is derived, never stored: see `isOrphaned`.
enum class ItemState { open, held, done, verified, dropped };

[[nodiscard]] std::string_view stateName(ItemState s);
[[nodiscard]] std::optional<ItemState> parseState(std::string_view name);

/// A typed relation stated by one item about another. Kinds are open strings with conventions (A5): `duplicates`, `causes`, `fixes`, `implements`,
/// `discusses`, `blocks`, `partOf`, `repliesTo`, `supersedes`, `tests`, `documents`. The core treats none specially.
struct Link
{
    std::string kind;
    std::string key;   ///< the other item's key, possibly in another layer or source
    bool operator==(const Link&) const = default;
};

/// Who made a change and when, read from the event's envelope: authorship is derived from the log, never written by a producer (A6).
struct Stamp
{
    WriterId writer;
    std::uint64_t lamport = 0;
    std::string time;   ///< display only
};

/// The latest lifecycle transition of an item, named with its actor (R-BB-3).
struct Transition
{
    ItemState from = ItemState::open, to = ItemState::open;
    std::string actor, reason;
    Stamp at;
};

/// What a producer hands `putLayer`: the layer item, plus the open fields the store keeps beside it. `LayerItem::number` is ignored (derived: an item's
/// place in its layer); `LayerItem::layer` is overridden by the layer named in the call.
struct ItemInput
{
    LayerItem item;
    std::string data;           ///< a JSON object, kind-specific (coverage, durations, a project field): A4, R-EXP-2. Empty: none
    std::string detailFormat;   ///< `text` (the default when empty) or `markdown` (A4)
    std::vector<DocumentAnchor> sourceAnchors{};  ///< durable source addresses with an explicit origin document
};

/// An item as the store holds it: the `LayerItem` (unchanged), and the fields the backbone adds.
struct StoredItem
{
    LayerItem item;                  ///< `item.key` is the identity; `item.number` is not kept (derived at snapshot)
    std::string source;              ///< the adapter that produced it
    std::string data;                ///< raw JSON object or empty
    std::string detailFormat;
    ItemState state = ItemState::open;
    std::set<std::string> tags;
    std::vector<Link> links;         ///< stated by this item, in the order stated
    Stamp created, updated;          ///< the first and the latest `item.put` (A6)
    std::optional<Transition> lastTransition;
    mutable std::uint64_t touchedBy = 0;   ///< scratch for `putLayer`'s vanished scan: never read by reducers, never in a snapshot
};

/// An item that links to a key, from the store's reverse index ("what implements this plan item?").
struct Backlink
{
    std::string fromKey, kind;
};

struct StringHash
{
    using is_transparent = void;
    [[nodiscard]] std::size_t operator()(std::string_view s) const noexcept { return std::hash<std::string_view>{}(s); }
};

/// What reducers fold events into. The core's reducers keep items, layers and the reverse link index; a later slice's reducers keep their own state in
/// `ext<T>()` (one default-constructed `T` per type, created on first use and rebuilt with the rest on every replay).
class StoreState
{
public:
    StoreState() = default;
    StoreState(const StoreState&) = delete;   // layers hold pointers into `items`
    StoreState& operator=(const StoreState&) = delete;
    StoreState(StoreState&&) = default;       // a move keeps the nodes, so the pointers stay valid
    StoreState& operator=(StoreState&&) = default;

    [[nodiscard]] StoredItem* find(std::string_view key);
    [[nodiscard]] const StoredItem* find(std::string_view key) const;
    /// Makes a new item in `layer` (last in the layer's order). The key must not exist.
    [[nodiscard]] StoredItem& create(std::string key, std::string layer);
    /// Moves an item to another layer (last in its order); a no-op for the layer it is in.
    void moveToLayer(StoredItem& item, const std::string& layer);
    /// Adds a link and its reverse entry, or replaces its receipt when restating an existing edge.
    [[nodiscard]] bool addLink(StoredItem& item, Link link, std::optional<std::string> seen = std::nullopt);
    [[nodiscard]] std::span<const DocumentAnchor> sourceAnchors(const StoredItem& item) const;
    [[nodiscard]] std::string_view linkReceipt(const StoredItem& item, std::size_t slot) const;
    /// Removes a link (and its reverse entry); false when it was not stated.
    [[nodiscard]] bool removeLink(StoredItem& item, const Link& link);
    /// State of type `T` for a reducer that is not the core's.
    template <class T>
    [[nodiscard]] T& ext()
    {
        std::any& slot = ext_[std::type_index(typeid(T))];
        if (!slot.has_value()) slot.emplace<T>();
        return *std::any_cast<T>(&slot);
    }

    /// The same state read without creating it: null when no reducer has used `T` yet.
    template <class T>
    [[nodiscard]] const T* extIf() const
    {
        const auto it = ext_.find(std::type_index(typeid(T)));
        return it == ext_.end() ? nullptr : std::any_cast<T>(&it->second);
    }

    std::unordered_map<std::string, StoredItem, StringHash, std::equal_to<>> items;
    std::map<std::string, std::vector<StoredItem*>, std::less<>> layers;                       ///< layer name to its items in first-put order
    std::unordered_map<std::string, std::vector<Backlink>, StringHash, std::equal_to<>> backlinks;   ///< target key to who links to it
    std::size_t skipped = 0;                          ///< events of a known kind whose payload a reducer could not use (kept in the log, not applied)
    std::map<std::string, std::size_t, std::less<>> unknownKinds;   ///< events with no reducer, by kind: kept in the log, skipped by the fold (A7)
    /// How many reducers' `ext<T>()` states are held, the core's own included.
    [[nodiscard]] std::size_t extensionCount() const { return ext_.size(); }

private:
    std::map<std::type_index, std::any> ext_;
};

/// Folds one event into the state. Must be a pure function of the state and the event (it runs again on every replay, in merge order).
using Reducer = std::function<void(StoreState&, const Event&)>;

/// Event kinds to reducers, keyed by the whole `name@version` string. Registration is explicit and local to a store (no static self-registration, whose
/// order is undefined), so B2 and B3 add their kinds in files of their own: `registerSubscriptionReducers(registry)` and so on, called where the store is made.
class ReducerRegistry
{
public:
    /// The core's kinds: `item.put@1`, `item.state@1`, `item.tag@1`, `item.untag@1`, `item.link@1`, `item.link@2`, `item.unlink@1`.
    [[nodiscard]] static ReducerRegistry core();
    /// Registers `reducer` for `kind`; false (and nothing changes) when the kind already has one.
    [[nodiscard]] bool add(std::string kind, Reducer reducer);
    [[nodiscard]] const Reducer* find(std::string_view kind) const;
    [[nodiscard]] std::size_t size() const;

private:
    std::unordered_map<std::string, Reducer, StringHash, std::equal_to<>> reducers_;
    bool core_ = false;
};

/// Which items an export or a query selects. Every set is optional and an empty set matches all; within a set any member matches, across sets all must (A11).
struct Query
{
    using NameSet = std::set<std::string, std::less<>>;
    NameSet layers, kinds, tags, states, sources;
    std::string text;   ///< a substring of the title or the detail
    /// Tag prefixes that hide an item unless the query names that tag exactly (data, not a constant: A11's `private/<actor>` convention). A snapshot that does
    /// not ask for a private item never carries it (R-BB-10).
    std::vector<std::string> hiddenTagPrefixes{"private/"};
};

/// What a `putItem` did.
enum class PutOutcome { created, updated, unchanged };

/// What a `putLayer` did: the events it cost are `added + changed + reopened + vanished`; an unchanged item costs none.
struct PutResult
{
    std::size_t added = 0;      ///< new keys, open
    std::size_t changed = 0;    ///< known keys whose content differed
    std::size_t reopened = 0;   ///< done or verified items that came back, set open
    std::size_t vanished = 0;   ///< items of this layer and source not offered, set done
    std::size_t unchanged = 0;
    std::size_t rejected = 0;   ///< items offered with an empty key or a `data` that is not a JSON object: not applied
};

/// A store's state at one point of its merge order, as text a reader can restore and then catch up from the log's tail instead of replaying the whole
/// log (`Store::checkpoint`, `Store::restore`; BACKBONE.md A22 and the B1b notes). Covers the core's state only: one taken while a later slice's reducer
/// keeps its own `ext<T>()` state (subscriptions, claims, views) says so, and `restore` refuses it rather than lose that state.
struct Checkpoint
{
    std::uint64_t head = 0;     ///< the lamport value of the last event folded (0: none): "a checkpoint at lamport N"
    std::uint64_t events = 0;   ///< the events folded: the position in a source holding exactly these events in this order, so `replay(source, events)` is the tail
    std::string json;           ///< `store-checkpoint-1`: the whole state, deterministic (the same events give the same bytes)
};

/// The store's construction: who writes, where new events go, and the display clock.
struct StoreOptions
{
    WriterId writer{"local", "local"};                  ///< stamped on events the store makes
    ReducerRegistry registry = ReducerRegistry::core();
    Log* sink = nullptr;                                ///< non-owning; receives the events the store makes (not those it merges); nullptr: kept in memory only
    std::function<std::string()> clock;                 ///< display time for events the store makes; empty: "". The core reads no clock itself (R-BB-7)
    /// Keep every event in memory (`events()`, the default) or only the state and a compact record of which events were seen: the heap per item of a replayed
    /// store falls by the events' share (SCALE.md). Without them a late event (one that sorts before the head) cannot be folded in place and the fold cannot be
    /// rebuilt from memory: `append` and `merge` drop it and count it (`droppedLate`), and `replay(source)` rebuilds by re-reading the source, which must then hold
    /// every event the store holds (the sink is the usual one). The snapshot is byte-identical either way.
    bool retainEvents = true;
    LinkPolicy linkPolicy;
};

/// The backbone's store. Events are held sorted by `(lamport, writer)`; the state is their fold. An event that sorts after every held event (the usual
/// case: the store's own writes) is folded in place in O(1); one that sorts earlier (another writer's older event arriving late) rebuilds the fold, O(n).
class Store
{
public:
    explicit Store(StoreOptions options = {});

    /// Merges the events of `source` from position `from` (replay, or catching up). Events already held are ignored (by writer and lamport), so overlapping
    /// reads are harmless. Not forwarded to the sink.
    void replay(const EventSource& source, std::uint64_t from = 0);
    /// Merges foreign or replayed events: sorted, de-duplicated, folded once. Not forwarded to the sink.
    void merge(std::vector<Event> events);
    /// Appends one event as given (its writer and lamport are the caller's) and forwards it to the sink. Returns false when an event with that writer and
    /// lamport is already held; if its content differs from the held one it is also counted in `conflicts()`.
    [[nodiscard]] bool append(const Event& e);
    /// Makes an event of this store's writer with the next lamport value, appends it and returns it (valid until the next call that adds an event).
    [[nodiscard]] const Event& emit(std::string kind, std::string subject, std::string payload);

    // Conveniences that build events (every one is an `emit`).
    /// Reconciles a re-derived layer by key (R-BB-2): a new key is open; a known key whose content differs is updated; a done or verified key that comes back
    /// is reopened (a dropped or held one is left as it is); an open or held key of this layer and source that is not offered is set done by the source.
    /// Nothing is deleted. Keys must be unique within `items`. Cost: events for the items that changed, plus one pass over the layer.
    [[nodiscard]] PutResult putLayer(const std::string& layer, const std::string& source, const std::vector<ItemInput>& items);
    [[nodiscard]] PutResult putLayer(const std::string& layer, const std::string& source, const std::vector<LayerItem>& items);
    /// Puts ONE item (an authored comment, a reply): at most one `item.put@1`. Unlike `putLayer` it looks for no vanished siblings and never changes a
    /// state, so putting one comment cannot close another. Errors: an empty key; a `data` that is not a JSON object.
    [[nodiscard]] std::expected<PutOutcome, std::string> putItem(const std::string& layer, const std::string& source, const ItemInput& item);
    /// Sets an item's state; `actor` names who (required). True when an event was made, false when the item already had that state.
    [[nodiscard]] std::expected<bool, std::string> setState(const std::string& key, ItemState state, const std::string& actor, const std::string& reason = {});
    /// Adds a tag (lower-case `[a-z0-9-/]`, 3.1). True when an event was made, false when the item already had it.
    [[nodiscard]] std::expected<bool, std::string> tag(const std::string& key, const std::string& tag, const std::string& actor);
    [[nodiscard]] std::expected<bool, std::string> untag(const std::string& key, const std::string& tag, const std::string& actor);
    /// States a typed relation and records what the policy selects. True for a new link or a changed receipt.
    [[nodiscard]] std::expected<bool, std::string> link(const std::string& key, const std::string& kind, const std::string& target, const std::string& actor);
    [[nodiscard]] std::expected<bool, std::string> unlink(const std::string& key, const std::string& kind, const std::string& target, const std::string& actor);

    struct PutLinksResult
    {
        std::size_t added = 0, restated = 0, removed = 0;
    };

    /// Reconciles one item's links of the named kinds. Validates the full instruction before emitting changes.
    [[nodiscard]] std::expected<PutLinksResult, std::string> putLinks(const std::string& key, std::span<const std::string> kinds,
        std::span<const Link> targets, const std::string& actor);
    [[nodiscard]] LinkHealth linkHealth(const Link& link, std::string_view seen = {}, const LinkHealthContext& context = {}) const;
    /// The receipt for an outgoing slot, or an empty view for unversioned links.
    /// The addresses supplied by the producer. The span is valid until the item is updated or the store is rebuilt.
    [[nodiscard]] std::span<const DocumentAnchor> sourceAnchors(const StoredItem& item) const { return state_.sourceAnchors(item); }
    [[nodiscard]] std::string_view linkReceipt(const StoredItem& source, std::size_t slot) const { return state_.linkReceipt(source, slot); }
    /// Audits a selected cut. An unchecked endpoint outside the selection does not fail a requirement.
    [[nodiscard]] std::vector<LinkFinding> auditLinks(const Query& selection = {}, const LinkHealthContext& context = {}) const;
    [[nodiscard]] const LinkPolicy& linkPolicy() const { return options_.linkPolicy; }

    // Reads.
    [[nodiscard]] const StoredItem* item(std::string_view key) const { return state_.find(key); }
    /// The items a query selects, by layer name then first-put order.
    [[nodiscard]] std::vector<const StoredItem*> items(const Query& q = {}) const;
    /// Applies the export selection to one item without collecting its layer.
    [[nodiscard]] bool matches(const StoredItem& it, const Query& q) const;
    /// Who links to `key`, from the reverse index.
    [[nodiscard]] std::vector<Backlink> linksTo(std::string_view key) const;
    /// The 1-based place of an item in its layer (what `READ ISSUE n` names); 0 when unknown.
    [[nodiscard]] int numberOf(std::string_view key) const;
    /// Who the events this store makes are from.
    [[nodiscard]] const WriterId& writer() const { return options_.writer; }
    /// The held events in merge order, verbatim (unknown kinds and fields included, A7). Empty without `retainEvents`; after `restore`, only those folded since.
    [[nodiscard]] const std::vector<Event>& events() const { return events_; }
    /// The events folded, whether or not they are held: the number `events()` would have after a full replay.
    [[nodiscard]] std::uint64_t eventCount() const { return eventCount_; }
    /// Late events dropped because `retainEvents` is off or they precede a restored checkpoint (see `StoreOptions::retainEvents`).
    [[nodiscard]] std::size_t droppedLate() const { return droppedLate_; }
    /// Events refused by `append`, `merge` or `replay` because a different event with the same writer and lamport came first: two writers share an id, or a
    /// log was altered. Counted per delivery. Only a held event can be compared, so a store without `retainEvents`, and the part before a restored
    /// checkpoint, cannot tell a different event from a repeat.
    [[nodiscard]] std::size_t conflicts() const { return conflicts_; }
    /// The lamport value of the last event in merge order (0 when empty).
    [[nodiscard]] std::uint64_t head() const { return eventCount_ == 0 ? 0 : headLamport_; }
    /// What this store holds, as a frontier: per writer, the highest lamport value folded (clause C4 of Fabric's contract: of ALL the events held).
    [[nodiscard]] Frontier frontier() const;
    /// First possibly unseen offset in the retained vector, or its size when caught up. An empty result means the reader needs records that are no longer held.
    [[nodiscard]] std::optional<std::size_t> firstUnseenEvent(const Frontier& from) const;
    /// Changes even when a restored checkpoint has the same event count as the previous history.
    [[nodiscard]] std::uint64_t restoreGeneration() const { return base_ ? base_->generation : 0; }
    /// The same, counting only values at or below `position`: what "everything up to this lamport value" means for the events held NOW. An event that
    /// arrives later is not covered, whatever its lamport value, unless its writer already has a higher one here.
    [[nodiscard]] Frontier frontierUpTo(std::uint64_t position) const;
    /// The state so far as a checkpoint, so a later reader can `restore` it and replay only the tail of the log.
    [[nodiscard]] Checkpoint checkpoint() const;
    /// Replaces everything (state, events held, what was seen) with a checkpoint's. Restore, then `replay(source, checkpoint.events)` equals a full replay byte
    /// for byte in the snapshot (the test). The error names the first problem and leaves the store as it was.
    [[nodiscard]] std::expected<void, std::string> restore(const Checkpoint& checkpoint);
    [[nodiscard]] const StoreState& state() const { return state_; }

    /// The store as JSON (`store-snapshot-1`), scoped by `q` (A11): layers by name, items in layer order with their state, tags, links, data, anchors,
    /// authorship and last transition. Deterministic: the same events give the same bytes.
    [[nodiscard]] std::string snapshotJson(const Query& q = {}) const;

private:
    /// Which lamport values each writer has already contributed, as runs: duplicates are found without holding the events. A writer's values are mostly
    /// consecutive, so a run costs a few words however long.
    class SeenSet
    {
    public:
        [[nodiscard]] bool contains(const WriterId& w, std::uint64_t lamport) const;
        void insert(const WriterId& w, std::uint64_t lamport);
        void clear() { runs_.clear(); }
        std::map<WriterId, std::map<std::uint64_t, std::uint64_t>> runs_;   ///< writer to run start to run end (inclusive)
    };

    void countIfConflicting(const Event& e);          ///< for an event whose writer and lamport were seen: compares it with the held one, if held
    void fold(const Event& e);
    void rebuild();                                  ///< resets to the restored checkpoint (or empty) and folds the held events
    void accept(const Event& e);                     ///< folds an event that sorts after everything folded, and notes it (copied if events are held)
    void accept(Event&& e);                          ///< the same, moving it into the held events
    void note(const Event& e);                       ///< the bookkeeping of one more event: count, head, seen
    [[nodiscard]] bool afterHead(const Event& e) const;
    [[nodiscard]] bool beforeBase(const Event& e) const;   ///< sorts at or before the restored checkpoint's head: that part of the log is not held
    void resetToBase();
    [[nodiscard]] std::string now() const { return options_.clock ? options_.clock() : std::string{}; }

    StoreOptions options_;
    std::vector<Event> events_;   ///< sorted by eventOrder; only those since the restored checkpoint, and none without `retainEvents`
    Event lastEmitted_;           ///< what `emit` returns when events are not retained
    StoreState state_;
    SeenSet seen_, baseSeen_;   ///< baseSeen_: what the restored checkpoint had seen (a rebuild starts from it)
    struct ReplayBase
    {
        std::uint64_t events, generation;   ///< discarded event count and the local restore sequence
        std::string json;
    };
    std::optional<ReplayBase> base_;   ///< the restored checkpoint: what a rebuild starts from
    WriterId headWriter_, baseWriter_;
    std::uint64_t headLamport_ = 0, baseLamport_ = 0, eventCount_ = 0;
    std::uint32_t droppedLate_ = 0;   ///< 32 bits each, so the two counters cost one word (the lean store budget is exact)
    std::uint32_t conflicts_ = 0;
    std::uint64_t epoch_ = 0;     ///< putLayer calls so far: the mark for `touchedBy`
};

/// True when an item has anchors and none of them resolves: derived, never stored (R-BB-3). An item with no anchors is waiting, not orphaned (3.2).
/// `resolves` is the index's answer for one anchor; the store holds no index.
[[nodiscard]] bool isOrphaned(const StoredItem& item, const std::function<bool(const Anchor&)>& resolves);

}  // namespace sub0canvas
