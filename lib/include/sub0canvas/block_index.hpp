#pragma once
/// @file block_index.hpp
/// Stable block identity. A block is a semantic part of a file (a function or method, as `foldRegions` finds them); its id is assigned when the block first
/// appears and carried through edits by reconciliation (signature, then name, then content similarity). Pure data, no I/O.

#include "sub0canvas/blocks.hpp"
#include "sub0canvas/hunks.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sub0canvas {

/// One semantic block of a file, with its stable identity and where it stands now. A live block keeps no token set and no text (docs/SCALE.md section 4, S1): the
/// strings below are views into the index's interned pool, so a `Block` is a small record, and a rule that needs a block's tokens or literals reads the text back
/// through the index's `TextSource`.
struct Block
{
    std::string id;                    ///< "b" and 12 hex digits, a deterministic BIRTH id (A16): stable for the life of the index; the same in a replay given the same birth revisions; never reused; opaque
    std::string_view path;             ///< interned: valid as long as the index it came from (or a copy of it) lives
    std::string_view name;             ///< as `foldRegions` names it (may be qualified: `Parser::term`); interned
    std::string_view signature;        ///< the signature line, whitespace collapsed; interned
    int first = 0, last = 0;           ///< the lines it spans now (1-based, inclusive, signature to closing line)
};

/// How a block's identity was carried through the last update of its file (for the log and the tests).
/// kept: same signature (logged only when its text changed); resigned: same name, new signature; renamed: similar body, new name; revived: a retired id
/// back; added: new; retired: gone, its items orphaned; merged: gone, its body now in another block that its items follow.
enum class Carry { kept, resigned, renamed, revived, added, retired, merged };

/// One line of the index's history: what happened to which id.
struct BlockEvent
{
    Carry carry = Carry::kept;
    std::string id, path, name, detail;   ///< `detail`: the old name of a renamed block, the old signature of a re-signed one, the survivor of a
                                          ///< merged one, the file a revived block was retired from, "edited" for a kept block whose text changed
    int turn = 0;                         ///< the turn it happened in (`setTurn`)
};

/// The birth revision of what is already there where a replay starts: replays that begin at different revisions then agree on the blocks they both find.
inline constexpr std::string_view kStartRevision = "start";

/// Where a `BlockIndex` reads text back when a rule needs text it does not hold (docs/SCALE.md section 4: "texts fetched from the document source when needed, never
/// held"). The index asks by path AND content id: `BlockIndex::textId(text)` of the text the index was given for that path, so a source keyed by object id (a git
/// blob) keeps its own map from `textId` to object and answers for the VERSION asked about, including the version a path had before the update in progress. The index never holds what a source returns beyond
/// the call that asked. An index with no source retains the current text of every path itself, which is what a caller that cannot serve old versions needs.
class TextSource
{
public:
    virtual ~TextSource() = default;
    /// The text of `path` whose content id is `textId`, or nullopt when it is not available (partial or shallow history: the rule then treats the block as unknown,
    /// never fails). The view stays valid until the next call on this source.
    [[nodiscard]] virtual std::optional<std::string_view> text(std::string_view path, std::uint64_t textId) const = 0;
};

namespace json { class Writer; }   // lib/internal/json_util.hpp: internal, only named here
class BlockIndex;
struct SnapshotSpec;
[[nodiscard]] std::string layeredJson(const SnapshotSpec& spec, const BlockIndex& index);
namespace projection { void writeIndexEvent(json::Writer& w, const BlockIndex& index, std::size_t i); }   // lib/src/projection.hpp

/// The index's history as a read-only random-access range of `BlockEvent`s, held compactly inside the index and materialised on access (an event is built when read:
/// the elements are values, so `const auto& e = log[i]` binds a temporary). Valid while its index lives and is not updated.
class EventLog
{
public:
    class iterator
    {
    public:
        using iterator_category = std::input_iterator_tag;
        using value_type = BlockEvent;
        using difference_type = std::ptrdiff_t;
        using pointer = const BlockEvent*;
        using reference = BlockEvent;
        iterator() = default;
        [[nodiscard]] BlockEvent operator*() const;
        iterator& operator++() { ++i_; return *this; }
        iterator operator++(int) { iterator t = *this; ++i_; return t; }
        [[nodiscard]] bool operator==(const iterator& o) const { return i_ == o.i_; }
        [[nodiscard]] bool operator!=(const iterator& o) const { return i_ != o.i_; }
    private:
        friend class EventLog;
        iterator(const BlockIndex* x, std::size_t i) : x_(x), i_(i) {}
        const BlockIndex* x_ = nullptr;
        std::size_t i_ = 0;
    };
    [[nodiscard]] std::size_t size() const;
    [[nodiscard]] bool empty() const { return size() == 0; }
    [[nodiscard]] BlockEvent operator[](std::size_t i) const;
    [[nodiscard]] BlockEvent front() const { return (*this)[0]; }
    [[nodiscard]] BlockEvent back() const { return (*this)[size() - 1]; }
    [[nodiscard]] iterator begin() const { return iterator{x_, 0}; }
    [[nodiscard]] iterator end() const { return iterator{x_, size()}; }
    /// The events from position `from` on, as a vector (what an API that takes `std::vector<BlockEvent>` is given).
    [[nodiscard]] std::vector<BlockEvent> from(std::size_t from) const;
private:
    friend class BlockIndex;
    explicit EventLog(const BlockIndex* x) : x_(x) {}
    const BlockIndex* x_;
};

/// What the index did, for tests and the benchmarks: counts, not behaviour.
struct BlockIndexStats
{
    std::size_t parses = 0;             ///< files outlined into blocks
    std::size_t textFetches = 0;        ///< texts read back from the source (or the retained texts) because a rule needed them
    std::size_t reviveCandidates = 0;   ///< retired blocks compared exactly during revive probes (a probe never scans every retired block)
    std::size_t mergeCandidates = 0;    ///< live blocks whose tokens were read back to confirm a merge (the rest were excluded by their filters)
};

/// Identity decisions made while changing the outliner for one file.
struct OutlinerReconciliation
{
    std::string path, language, from, to;
    int turn = 0;
    std::vector<std::string> carried, added, unplaced;
    /// The identity kinds of the languages whose kinds changed (empty when only the reader did).
    std::map<std::string, std::vector<std::string>> identityFrom{}, identityTo{};
    std::map<std::string, std::string> docCommentsTo{};   ///< `inside` or `outside`, for the languages whose setting for the comments above a declaration changed
    std::map<std::string, std::uint32_t> depthFrom{}, depthTo{};   ///< the depth limits of those languages, where they had or have one
};

/// The `identity` member of a document's configuration, `{"python":["class","function"]}`; a refusal names what is wrong. `Languages::validate` checks the
/// names against a registry.
[[nodiscard]] std::expected<IdentityPolicy, std::string> parseIdentityPolicy(std::string_view json);
[[nodiscard]] std::string identityPolicyJson(const IdentityPolicy& policy);

/// The outliner that read a file's current text.
struct OutlinerInfo
{
    std::string_view language, provider;
    OutlineSupport support = OutlineSupport::none;
};

/// One row of a coverage report (R-BLK-16): the files of one language and extension that no tree-sitter grammar reads. `extension` is set only when the
/// language is unknown.
struct CoverageKey
{
    std::string language, extension, provider;
    OutlineSupport support = OutlineSupport::none;
    auto operator<=>(const CoverageKey&) const = default;
};

/// Rows and their file counts, in report order.
using Coverage = std::map<CoverageKey, std::size_t>;

/// "tree", "legacy" or "none".
[[nodiscard]] std::string_view supportName(OutlineSupport support);
/// Count one file. A file read by a tree-sitter grammar is not a gap and is not counted.
void countCoverage(Coverage& coverage, std::string_view path, const OutlinerInfo& outliner);
/// The rows as a JSON array of `{language, extension?, provider, support, files}`.
[[nodiscard]] std::string coverageJson(const Coverage& coverage);

/// One file of a change given to `BlockIndex::update`.
struct FileUpdate
{
    std::string path;                       ///< the file's path in the document
    std::optional<std::string_view> text;   ///< its new text, which must outlive the call; nullopt for a file the change removes or renames away
};

/// Every block of a document, with identities that survive edits. Feed it each file's new text after any change (`update` is cheap when the text is the
/// same); ask it where an id is now, or which block holds a line.
///
/// Compact and lazy (S1, docs/SCALE.md): a block is about a hundred bytes, its strings are interned, and the index holds no file text and no token sets. A rule that
/// needs text (a similarity test against an old block, a merge, a literal) reads it back through the `TextSource` (or, with no source, the index's own retained
/// copy of each path's current text). Ids are deterministic birth ids; lookups by id are O(1); a revive probe consults indexes, never every retired block.
/// An index and its copies share one string pool, so they must not be updated from different threads at the same time.
class BlockIndex
{
public:
    BlockIndex();
    /// Use a fixed language registry for this index and its copies. Null selects defaultLanguages().
    explicit BlockIndex(std::shared_ptr<const Languages> languages);
    BlockIndex(const BlockIndex& other);
    BlockIndex(BlockIndex&& other) noexcept;
    BlockIndex& operator=(const BlockIndex& other);
    BlockIndex& operator=(BlockIndex&& other) noexcept;
    ~BlockIndex();

    /// Reconcile the blocks of `path` with its new text. In order, a new block keeps the id of an unmatched old block of the same file that has
    ///   1. the same signature and name (a SYMBOL replace, a body edit, a move within the file),
    ///   2. the same name, when that name is unique on both sides (a signature change),
    ///   3. a body similar enough (token Jaccard >= 0.5; a rename),
    /// or else revives a RETIRED id with the same signature and name (from another file only with a similar body) or a near-identical body (a block deleted and written again, a move across files);
    /// or else gets a new id. An old block left unmatched is retired: when most of its body now lives in one block (token containment >= 0.6) it is
    /// recorded as MERGED into that block, whose id its layer items follow; otherwise its items are orphans.
    /// The old text a rule needs is read through the `TextSource` (`setTextSource`); one it cannot supply makes those blocks unknown to the similarity rules (they are retired, never merged
    /// or renamed), never an error.
    void update(const std::string& path, const std::string& text);
    /// Every file of one change, in the order that keeps a block moved between them its id, whatever order they are given in: the removed ones first, in the
    /// order given, then the others by how much their text grew, the one that shrank most first (ties by path). A removed path is updated with empty text.
    /// `updated`, when given, is called after each file with its position in `changes`. Use this for a change of more than one file.
    void update(std::span<const FileUpdate> changes, const std::function<void(std::size_t)>& updated = {});
    /// Select providers for subsequent updates. The first update of a path rechecks its provider even when its bytes are unchanged.
    void setLanguages(std::shared_ptr<const Languages> languages);
    [[nodiscard]] const std::vector<OutlinerReconciliation>& outlinerReconciliations() const;
    /// Which kinds of block carry identity (R-BLK-12), refused when the registry does not offer them. Files whose kinds change are reconciled on their
    /// current text and reported with the other reconciliations: a block of a kind still carried keeps its id, a kind added is born or comes back, and a
    /// kind dropped is held unplaced, not retired. A file whose text cannot be had is reconciled at its next update.
    [[nodiscard]] std::expected<void, std::string> setIdentityPolicy(const IdentityPolicy& policy);
    [[nodiscard]] const IdentityPolicy& identityPolicy() const;
    /// What read `path` at its last update; nullopt for a path the index was never given. The views live as long as the index.
    [[nodiscard]] std::optional<OutlinerInfo> outlinerOf(std::string_view path) const;
    /// The turn later events are stamped with.
    void setTurn(int turn) { turn_ = turn; }
    /// The revision a block born now is born in, for its birth id (A16, DECISIONS.md section 3): an id is a hash of (this, path, signature, ordinal among identical
    /// births), so replays given the same revisions derive the same ids with no counter. Empty (the default): the turn number stands in.
    /// A replay of commits gives `kStartRevision` for the state it starts from (a commit with no parent included) and then each commit's id.
    void setBirthRevision(std::string_view revision);

    /// Where old text is read back (see `TextSource`), or nullptr: the index then retains each path's current text itself. The source is not owned, must outlive the
    /// index and any copy, and must serve every text the index was given until the update that replaces it has finished. Set it before the first `update`.
    void setTextSource(const TextSource* source);
    /// The content id of a text: a 64-bit hash that is the same on every machine and run (never `std::hash`), what `TextSource` is asked for and what a file's blocks are
    /// keyed by.
    [[nodiscard]] static std::uint64_t textId(std::string_view text);
    /// The live block of that id, or of the block it was merged into; nullptr when the id is retired without a successor (its items are orphans).
    [[nodiscard]] const Block* resolve(const std::string& id) const;
    /// Whether a change of reader left this id without a block (R-BLK-10): the code may well be there, so its items are placed by path and line.
    [[nodiscard]] bool unplaced(const std::string& id) const;
    /// The provider's local name of this live block. Empty when the id is absent.
    [[nodiscard]] std::string_view leafName(std::string_view id) const;
    /// The innermost live block of `path` that holds `line`, or nullptr (text outside every block).
    [[nodiscard]] const Block* at(const std::string& path, int line) const;
    /// The live blocks of `path`, in file order.
    [[nodiscard]] std::vector<const Block*> blocks(const std::string& path) const;
    /// Every live block of every file, files in path order.
    [[nodiscard]] std::vector<const Block*> all() const;
    /// Live block IDs matching a provider's exact or local name, in the same order as all().
    [[nodiscard]] std::vector<std::string> named(std::string_view name, std::string_view path = {}) const;
    /// How many blocks are live, and how many retired ones the index remembers.
    [[nodiscard]] std::size_t liveCount() const;
    [[nodiscard]] std::size_t retiredCount() const;
    /// The string literals of each live block of `path` (in file order, as `blocks(path)`): what issue localisation matches. Read back from the text, so empty sets
    /// when the source cannot supply it.
    [[nodiscard]] std::vector<std::set<std::string>> literals(const std::string& path) const;
    /// What happened to ids, in order.
    [[nodiscard]] EventLog events() const { return EventLog{this}; }
    [[nodiscard]] BlockIndexStats stats() const;
private:
    friend class EventLog;
    friend std::string layeredJson(const SnapshotSpec& spec, const BlockIndex& index);       // the one writer of the index's members
    friend void projection::writeIndexEvent(json::Writer& w, const BlockIndex& index, std::size_t i);   // the query's `events` operation
    struct State;
    /// Event `i` written as the projection's JSON object (what `events()[i]` would be, without building it).
    void writeEventJson(json::Writer& w, std::size_t i) const;
    /// The members of the index (`blocks`, `retired`, `eventsFrom`, `events` from that position on) into the caller's open object, with no intermediate string,
    /// and a byte count near what they take, to size the caller's buffer.
    /// `blockHunks`, when given, are written on the events of `hunkTurn` of the blocks they name.
    void writeJsonMembers(json::Writer& w, std::size_t eventsFrom, const std::map<std::string, std::vector<HunkSpan>>* blockHunks = nullptr, int hunkTurn = 0, const Coverage* coverage = nullptr) const;
    [[nodiscard]] std::size_t jsonSizeHint(std::size_t eventsFrom) const;
    void writeRetired(json::Writer& w) const;
    [[nodiscard]] BlockEvent eventAt(std::size_t i) const;
    [[nodiscard]] std::size_t eventCount() const;
    int turn_ = 0;
    std::unique_ptr<State> s_;
};

/// The events of one id and of every id merged into it, in order: the identity history of a section.
[[nodiscard]] std::vector<BlockEvent> blockHistory(const BlockIndex& index, const std::string& id);

}  // namespace sub0canvas
