// The block index that gives every function a stable id (docs/clean/block-identity/), and the JSON of a block and its history.
#include "sub0canvas/block_index.hpp"

#include "block_json.hpp"
#include "hash.hpp"
#include "json_util.hpp"
#include "scan.hpp"

#include <algorithm>
#include <array>
#include <span>
#include <cstdint>
#include <stdexcept>
#include <cctype>
#include <cstring>
#include <deque>
#include <format>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <tuple>
#include <unordered_map>

namespace sub0canvas {

std::string_view projection::carryName(Carry c)
{
    switch (c) {
    case Carry::kept: return "kept";
    case Carry::resigned: return "resigned";
    case Carry::renamed: return "renamed";
    case Carry::revived: return "revived";
    case Carry::added: return "added";
    case Carry::retired: return "retired";
    case Carry::merged: return "merged";
    }
    return "?";
}

namespace {

using projection::carryName;
using scan::splitViews;
using hashing::Hash;
using hashing::kMul;
using hashing::mix64;
using hashing::hashBytes;
using hashing::hashView;

constexpr double kRenameJaccard = 0.5;    ///< body similarity at which an unmatched block is the same block renamed
constexpr double kReviveJaccard = 0.8;    ///< body similarity at which a new block brings back a retired id (a block written again)
constexpr double kMergeContainment = 0.6; ///< share of a retired block's tokens found in one live block for it to count as merged into that block
constexpr std::size_t kMinTokensToCompare = 3;   ///< below this a body is too small for similarity to mean anything

}  // namespace

// ---- the block index ----------------------------------------------------------------------------------------------------------------------------------
//
// S1 (docs/SCALE.md sections 3-4, docs/BACKBONE.md): the index keeps a compact record per block and nothing else per block. What it does not hold, it derives again
// from text it reads back through a `TextSource`; what it must find quickly, it finds through an index:
//   * ids: a flat table, id -> (file, position): `resolve` is O(1), `at` walks one file's blocks;
//   * strings: interned in a pool the copies of an index share, so a block holds three views and an int pair, never a string of its own (the id apart: 13 characters,
//     inside the small-string buffer);
//   * the retired: a revive probe consults a (signature, name) table and a prefix-filter posting index over token ranks, so only blocks that can reach the 0.8 threshold
//     are compared, and the comparison is the same exact rule as before (the filter has no false negatives, see `reviveProbe`);
//   * merge candidates: every live block carries a 128-bit token filter, an exact pre-test with no false negatives (a block holding 60% of a body's tokens passes), after
//     which the few survivors are confirmed from their text. The scan over live blocks remains (cheap: a few bit tests per block); S2's inverted index removes it.
// Identity decisions are those of the set-based implementation: the same rules, the same tie orders (by id, and by path then position), tested by test_doc_layers,
// test_attempt_replay, test_consumer_contract and the corpus truth.

namespace {

constexpr Hash kTokenSeed = 0x70C3A5ULL;
constexpr Hash kIdMask = (Hash{1} << 48) - 1;

/// The id of a block as text: "b" and its 48-bit key in 12 lowercase hex digits (13 characters: inside the small-string buffer, no allocation).
/// `idText` into a caller's buffer (a writer needs no `std::string`).
inline void idChars(Hash key, char (&buf)[13])
{
    static constexpr char digits[] = "0123456789abcdef";
    buf[0] = 'b';
    for (int i = 0; i < 12; ++i) buf[1 + i] = digits[(key >> (44 - 4 * i)) & 15];
}

[[nodiscard]] std::string idText(Hash key)
{
    char buf[13];
    idChars(key, buf);
    return std::string(buf, 13);
}

/// The key of an id written by `idText`; 0 for any other text (an id of another scheme resolves to nothing).
[[nodiscard]] Hash idKey(std::string_view id)
{
    if (id.size() != 13 || id[0] != 'b') return 0;
    Hash key = 0;
    for (std::size_t i = 1; i < 13; ++i) {
        const char c = id[i];
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (d < 0) return 0;
        key = key << 4 | static_cast<Hash>(d);
    }
    return key;
}

/// `collapse(lines joined by "\n")` of the lines `from..to` (1-based) into `out`, without building the joined text: whitespace runs become one space, trailing
/// spaces and braces go.
void collapseLines(const std::vector<std::string_view>& lines, int from, int to, std::string& out)
{
    out.clear();
    for (int k = from; k <= to; ++k) {
        for (const char c : lines[static_cast<std::size_t>(k) - 1]) {
            if (std::isspace(static_cast<unsigned char>(c))) { if (!out.empty() && out.back() != ' ') out += ' '; }
            else out += c;
        }
        if (!out.empty() && out.back() != ' ') out += ' ';   // the "\n" that ends the line
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '{')) out.pop_back();
}

/// The bytes a token is made of: ASCII letters, digits and `_`, whatever the locale (ids come from tokens). `isalnum` asked of each byte was a tenth of
/// replaying real history.
constexpr std::array<bool, 256> kWordByte = [] {
    std::array<bool, 256> word{};
    for (int c = '0'; c <= '9'; ++c) word[static_cast<std::size_t>(c)] = true;
    for (int c = 'a'; c <= 'z'; ++c) word[static_cast<std::size_t>(c)] = word[static_cast<std::size_t>(c - 'a' + 'A')] = true;
    word['_'] = true;
    return word;
}();

/// Calls `emit(token)` for each identifier or number of `line` outside string and character literals; `//` starts a comment. (One scanner for tokens, one for literals.)
template <class Emit>
void scanTokens(std::string_view line, Emit&& emit)
{
    for (std::size_t i = 0; i < line.size();) {
        const char c = line[i];
        if (c == '"' || c == '\'') {
            std::size_t j = i + 1;
            for (; j < line.size() && line[j] != c; ++j) if (line[j] == '\\' && j + 1 < line.size()) ++j;
            i = j + 1;
            continue;
        }
        if (c == '/' && i + 1 < line.size() && line[i + 1] == '/') break;
        if (kWordByte[static_cast<unsigned char>(c)]) {
            std::size_t j = i;
            while (j < line.size() && (kWordByte[static_cast<unsigned char>(line[j])] || line[j] == '.')) ++j;
            emit(line.substr(i, j - i));
            i = j;
            continue;
        }
        ++i;
    }
}

/// The contents of the string and character literals of `line`, into `literals`.
void scanLiterals(std::string_view line, std::set<std::string>& literals)
{
    for (std::size_t i = 0; i < line.size();) {
        const char c = line[i];
        if (c == '"' || c == '\'') {
            std::string lit;
            std::size_t j = i + 1;
            for (; j < line.size() && line[j] != c; ++j) {
                if (line[j] == '\\' && j + 1 < line.size()) ++j;
                lit += line[j];
            }
            if (!lit.empty()) literals.insert(lit);
            i = j + 1;
            continue;
        }
        if (c == '/' && i + 1 < line.size() && line[i + 1] == '/') break;
        if (kWordByte[static_cast<unsigned char>(c)]) {
            std::size_t j = i;
            while (j < line.size() && (kWordByte[static_cast<unsigned char>(line[j])] || line[j] == '.')) ++j;
            i = j;
            continue;
        }
        ++i;
    }
}

/// A 128-bit one-hash token filter: no false negatives, so "a block holds at least k of these tokens" can only be over-reported (SCALE.md section 4: the exact rule
/// confirms every candidate).
struct Bloom
{
    std::uint64_t w[2] = {0, 0};
    void add(Hash h) { const unsigned b = static_cast<unsigned>(h >> 17) & 127U; w[b >> 6] |= std::uint64_t{1} << (b & 63U); }
    [[nodiscard]] bool has(Hash h) const { const unsigned b = static_cast<unsigned>(h >> 17) & 127U; return (w[b >> 6] >> (b & 63U) & 1U) != 0; }
};

struct Pool;
constexpr std::uint32_t kInternedLeaf = std::uint32_t{1} << 31;

/// A block as the index holds it: the public record plus what the rules need and the text cannot give cheaply (where the signature line is, a hash of the
/// collapsed text, the token filter).
struct LiveBlock : Block
{
    int sigLine = 0;       ///< the signature line (`first` is the first decorator when there is one); scanning for tokens skips lines up to it
    std::uint32_t leafNameRef = 0;  ///< offset into name, or a marked pool ID for a distinct provider alias
    Hash bodyHash = 0;     ///< of the collapsed text of first..last: an edit changes it, a reflow does not
    Bloom bloom;           ///< of the tokens of the body

    [[nodiscard]] std::string_view localName(const Pool& pool) const;
};

/// Sorted, de-duplicated token hashes: the exact token set of a block, derived from its text when a rule needs it.
using Tokens = std::vector<Hash>;

[[nodiscard]] std::size_t overlap(const Tokens& a, const Tokens& b)
{
    std::size_t both = 0;
    for (auto x = a.begin(), y = b.begin(); x != a.end() && y != b.end();) {
        if (*x < *y) ++x;
        else if (*y < *x) ++y;
        else { ++both; ++x; ++y; }
    }
    return both;
}

[[nodiscard]] double jaccardOf(const Tokens& a, const Tokens& b)
{
    if (a.size() < kMinTokensToCompare || b.size() < kMinTokensToCompare) return 0.0;
    const std::size_t both = overlap(a, b);
    return static_cast<double>(both) / static_cast<double>(a.size() + b.size() - both);
}

[[nodiscard]] double containmentOf(const Tokens& part, const Tokens& whole)
{
    if (part.size() < kMinTokensToCompare) return 0.0;
    return static_cast<double>(overlap(part, whole)) / static_cast<double>(part.size());
}

/// The tokens of block `b` from the lines of the text it was indexed at. The signature (and decorator) lines are not scanned unless the block is one line.
[[nodiscard]] Tokens tokensOfBlock(const std::vector<std::string_view>& lines, const LiveBlock& b)
{
    // Each token once, then sorted: a body names the same few things over and over, and sorting every occurrence cost more than finding them. The set is
    // open addressing in a power of two of slots, at most half full; 0 marks an empty slot, so a hash of 0 is noted apart.
    Tokens t;
    std::array<Hash, 256> first{};   // most bodies fit here, and cost no allocation for it
    std::vector<Hash> larger;
    std::span<Hash> seen = first;
    bool zero = false;
    const auto put = [&seen](Hash h) {
        const std::size_t mask = seen.size() - 1;
        std::size_t at = static_cast<std::size_t>(h) & mask;
        while (seen[at] != 0 && seen[at] != h) at = (at + 1) & mask;
        if (seen[at] == h) return false;
        seen[at] = h;
        return true;
    };
    for (int k = std::max(1, b.first); k <= b.last && static_cast<std::size_t>(k) <= lines.size(); ++k)
        if (k > b.sigLine || b.first == b.last)
            scanTokens(lines[static_cast<std::size_t>(k) - 1], [&](std::string_view x) {
                const Hash h = hashView(x, kTokenSeed);
                if (h == 0) { zero = true; return; }
                if (!put(h)) return;
                t.push_back(h);
                if (2 * t.size() > seen.size()) {
                    larger.assign(2 * seen.size(), 0);
                    seen = larger;
                    for (const Hash kept : t) static_cast<void>(put(kept));
                }
            });
    if (zero) t.push_back(0);
    std::sort(t.begin(), t.end());
    return t;
}

/// The smallest overlap that `double(both) / double(n) >= threshold` allows, computed with the same arithmetic as the comparison so a filter built on it can never
/// disagree with the rule.
[[nodiscard]] std::size_t leastOverlap(std::size_t n, double threshold)
{
    std::size_t both = static_cast<std::size_t>(threshold * static_cast<double>(n));
    both = both > 1 ? both - 1 : 0;
    while (static_cast<double>(both) / static_cast<double>(n) < threshold) ++both;
    return both;
}

}  // namespace

namespace {

/// The compact history record of one event: the strings are interned, and the id and any block named in `detail` are keys.
struct Ev
{
    Hash id = 0;
    Hash detail = 0;                 ///< detailKind 1: an interned string id; 2: a block key
    std::uint32_t path = 0, name = 0;
    std::int32_t turn = 0;
    Carry carry = Carry::kept;
    std::uint8_t detailKind = 0;     ///< 0: none
};

/// One string pool: bytes in chunks that never move, so a view stays valid for the life of the pool; an open-addressing table over them. Also the token ranks (below).
struct Pool
{
    static constexpr std::size_t kChunk = 64 * 1024;
    std::vector<std::unique_ptr<char[]>> chunks;
    char* cur = nullptr;
    std::size_t left = 0;
    /// The strings by id, in fixed chunks (no doubling slack, a shift and a mask to index). Id 0 is the empty string.
    static constexpr std::size_t kSpanShift = 10, kSpanChunk = std::size_t{1} << kSpanShift;
    std::vector<std::unique_ptr<std::string_view[]>> spanChunks;
    std::size_t spanCount = 0;
    Pool() { addSpan(std::string_view{}); }
    Pool(const Pool&) = delete;
    Pool& operator=(const Pool&) = delete;
    void addSpan(std::string_view v)
    {
        if ((spanCount & (kSpanChunk - 1)) == 0) spanChunks.push_back(std::make_unique<std::string_view[]>(kSpanChunk));
        spanChunks[spanCount >> kSpanShift][spanCount & (kSpanChunk - 1)] = v;
        ++spanCount;
    }
    [[nodiscard]] std::string_view span(std::size_t id) const { return spanChunks[id >> kSpanShift][id & (kSpanChunk - 1)]; }
    std::vector<std::uint32_t> table = std::vector<std::uint32_t>(1024, 0);
    std::unordered_map<Hash, std::uint32_t> ranks;             // token hash -> rank, by first sight: the order of the revive prefix filter
    std::uint32_t nextRank = 1;

    std::uint32_t intern(std::string_view s)
    {
        if (s.empty()) return 0;
        const Hash h = hashView(s, 0x5EED);
        const std::size_t mask = table.size() - 1;
        std::size_t i = static_cast<std::size_t>(h) & mask;
        for (; table[i] != 0; i = (i + 1) & mask) if (span(table[i]) == s) return table[i];
        char* dst = allocate(s.size());
        std::memcpy(dst, s.data(), s.size());
        addSpan(std::string_view{dst, s.size()});
        const auto id = static_cast<std::uint32_t>(spanCount - 1);
        table[i] = id;
        if (spanCount * 10 > table.size() * 7) grow();
        return id;
    }
    [[nodiscard]] std::string_view view(std::uint32_t id) const { return span(id); }
    [[nodiscard]] std::string_view internView(std::string_view s) { return view(intern(s)); }
    /// The rank of a token: assigned the first time the token is asked about, so common tokens rank low and the first tokens a prefix filter keeps are the newest, which
    /// are the rarest in practice. Any total order is correct; this one keeps the postings short.
    [[nodiscard]] std::uint32_t rankOf(Hash token)
    {
        const auto [it, inserted] = ranks.try_emplace(token, nextRank);
        if (inserted) ++nextRank;
        return it->second;
    }

private:
    char* allocate(std::size_t n)
    {
        if (n > kChunk / 4) {
            chunks.push_back(std::make_unique<char[]>(n));
            return chunks.back().get();
        }
        if (left < n) {
            chunks.push_back(std::make_unique<char[]>(kChunk));
            cur = chunks.back().get();
            left = kChunk;
        }
        char* p = cur;
        cur += n;
        left -= n;
        return p;
    }
    void grow()
    {
        std::vector<std::uint32_t> bigger(table.size() * 2, 0);
        const std::size_t mask = bigger.size() - 1;
        for (std::size_t id = 1; id < spanCount; ++id) {
            std::size_t i = static_cast<std::size_t>(hashView(span(id), 0x5EED)) & mask;
            while (bigger[i] != 0) i = (i + 1) & mask;
            bigger[i] = static_cast<std::uint32_t>(id);
        }
        table = std::move(bigger);
    }
};

/// id key -> (file, position): open addressing with backward-shift deletion (no tombstones), keys are well-mixed already so the low bits index.
struct IdTable
{
    struct Slot { Hash key = 0; std::uint32_t file = 0, pos = 0; };
    std::vector<Slot> slots = std::vector<Slot>(16);
    std::size_t count = 0;

    [[nodiscard]] const Slot* find(Hash key) const
    {
        const std::size_t mask = slots.size() - 1;
        for (std::size_t i = static_cast<std::size_t>(key) & mask; slots[i].key != 0; i = (i + 1) & mask) if (slots[i].key == key) return &slots[i];
        return nullptr;
    }
    void put(Hash key, std::uint32_t file, std::uint32_t pos)
    {
        if ((count + 1) * 10 > slots.size() * 7) grow();
        const std::size_t mask = slots.size() - 1;
        std::size_t i = static_cast<std::size_t>(key) & mask;
        for (; slots[i].key != 0; i = (i + 1) & mask) if (slots[i].key == key) { slots[i] = {key, file, pos}; return; }
        slots[i] = {key, file, pos};
        ++count;
    }
    void erase(Hash key)
    {
        const std::size_t mask = slots.size() - 1;
        std::size_t i = static_cast<std::size_t>(key) & mask;
        for (; slots[i].key != key; i = (i + 1) & mask) if (slots[i].key == 0) return;
        --count;
        for (std::size_t j = (i + 1) & mask;; j = (j + 1) & mask) {   // shift the following run back over the hole
            if (slots[j].key == 0) break;
            const std::size_t home = static_cast<std::size_t>(slots[j].key) & mask;
            if (((j - home) & mask) >= ((j - i) & mask)) { slots[i] = slots[j]; i = j; }
        }
        slots[i] = Slot{};
    }
private:
    void grow()
    {
        std::vector<Slot> old = std::move(slots);
        slots.assign(old.size() * 2, Slot{});
        count = 0;
        for (const Slot& s : old) if (s.key != 0) put(s.key, s.file, s.pos);
    }
};

std::string_view LiveBlock::localName(const Pool& pool) const
{
    return (leafNameRef & kInternedLeaf) != 0 ? pool.view(leafNameRef & ~kInternedLeaf) : name.substr(leafNameRef);
}

struct FileState
{
    std::string_view path;             ///< interned
    std::uint32_t pathId = 0, outlinerId = 0;
    Hash textId = 0;                   ///< of the text the blocks were found in
    std::size_t textSize = 0;
    bool indexed = false;
    bool registryDirty = false;
    std::uint16_t policy = 0;          ///< the one of `State::policies` its blocks were found under (0: none); here it fills padding
    OutlineSupport support = OutlineSupport::none;
    std::string retainedText;          ///< only when the index has no TextSource
    std::vector<LiveBlock> blocks;     ///< in file order
};


struct IndexedOutliner { std::string_view language, provider; };

/// A retired block: what the revive and merge rules need of it, and where its items went.
struct Retired
{
    std::string_view path, name, signature;
    Hash mergedInto = 0;               ///< a block key; 0: none (an orphan)
    bool unplaced = false;              ///< a new provider or identity policy could not place the identity
    bool held = false;                  ///< dropped by an identity policy: only its own declaration brings it back, never a similar body
    std::uint32_t line = 0;             ///< of a held one: its declaration line, which orders identical declarations
    Tokens tokens;                     ///< exact, kept because the old text is gone by the time the rule asks (a revival after the file changed)
};

}  // namespace

struct BlockIndex::State
{
    std::shared_ptr<Pool> pool = std::make_shared<Pool>();
    std::shared_ptr<const Languages> languages;
    std::vector<std::shared_ptr<const IdentityPolicy>> policies;   ///< each one set, shared so a checkpoint copy is cheap
    std::uint16_t policy = 0;                                      ///< the one in force: its place in `policies` plus one, 0 for none
    std::map<std::uint32_t, std::vector<std::string_view>> regions;   ///< by file: the languages of its embedded regions that carry identity
    const TextSource* source = nullptr;
    std::string birthRevision;
    std::vector<FileState> files;
    std::map<std::string_view, std::uint32_t> byPath;               // path order, as the std::map<std::string> it replaces
    IdTable live;
    std::size_t liveBlocks = 0;
    std::map<Hash, Retired> retired;                                // by key, which is by id text order
    std::unordered_multimap<Hash, Hash> bySignature;                // hash(signature, name) -> retired key
    std::unordered_map<std::uint32_t, std::vector<Hash>> postings;  // token rank -> retired keys whose revive prefix holds it
    std::vector<IndexedOutliner> outlinerNames;
    std::map<std::string_view, std::map<std::string_view, std::size_t>> outliners;
    std::size_t unplacedCount = 0;
    std::vector<OutlinerReconciliation> reconciliations;
    std::deque<Ev> events;   // chunked: no doubling slack on a log that only grows
    BlockIndexStats stats;

    [[nodiscard]] const Languages& registry() const { return languages ? *languages : defaultLanguages(); }
    [[nodiscard]] const IdentityPolicy* policyAt(std::uint32_t id) const { return id == 0 ? nullptr : policies[id - 1].get(); }

    /// The languages whose blocks a file holds: its own, then those of its regions that carry identity.
    [[nodiscard]] std::vector<std::string_view> languagesOf(std::uint32_t f) const
    {
        const FileState& file = files[f];
        std::vector<std::string_view> read;
        if (file.outlinerId != 0 && !outlinerNames[file.outlinerId - 1].provider.empty()) read.push_back(outlinerNames[file.outlinerId - 1].language);
        if (const auto found = regions.find(f); found != regions.end())
            for (const auto language : found->second)
                if (std::ranges::find(read, language) == read.end()) read.push_back(language);
        return read;
    }

    /// The languages of `read` whose identity kinds differ between the two policies, with the kinds under each.
    bool changedKinds(const std::vector<std::string_view>& read, const IdentityPolicy* before, const IdentityPolicy* after,
                      OutlinerReconciliation* report) const
    {
        static const IdentityPolicy none;
        bool changed = false;
        for (const auto language : read) {
            auto was = registry().identityKinds(language, before ? *before : none), is = registry().identityKinds(language, after ? *after : none);
            const auto depthIn = [&](const IdentityPolicy* policy) -> std::uint32_t {   // 0: no limit
                if (!policy) return 0;
                const auto found = policy->depth.find(language);
                return found == policy->depth.end() ? 0 : found->second;
            };
            const std::uint32_t deepWas = depthIn(before), deepIs = depthIn(after);
            const bool outsideWas = before && before->docCommentsOutside.contains(language), outsideIs = after && after->docCommentsOutside.contains(language);
            if (was == is && deepWas == deepIs && outsideWas == outsideIs) continue;
            changed = true;
            if (!report) continue;
            report->identityFrom.insert_or_assign(std::string(language), std::move(was));
            report->identityTo.insert_or_assign(std::string(language), std::move(is));
            if (deepWas) report->depthFrom.insert_or_assign(std::string(language), deepWas);
            if (deepIs) report->depthTo.insert_or_assign(std::string(language), deepIs);
            if (outsideWas != outsideIs) report->docCommentsTo.insert_or_assign(std::string(language), outsideIs ? "outside" : "inside");
        }
        return changed;
    }

    [[nodiscard]] bool regrains(std::uint32_t f) const
    {
        const FileState& file = files[f];
        return file.indexed && file.policy != policy && changedKinds(languagesOf(f), policyAt(file.policy), policyAt(policy), nullptr);
    }

    [[nodiscard]] static Hash signatureKey(std::string_view signature, std::string_view name) { return hashView(name, hashView(signature, 0x516)); }

    /// The text of file `f` as it was when its content id was `textId`, or nullopt. Views into the source's buffer or the retained text: use before the next call.
    [[nodiscard]] std::optional<std::string_view> fetch(std::uint32_t f, Hash textId)
    {
        ++stats.textFetches;
        const FileState& fs = files[f];
        if (source != nullptr) return source->text(fs.path, textId);
        if (fs.indexed && fs.textId == textId) return std::string_view{fs.retainedText};
        return std::nullopt;
    }

    /// The revive prefix of a token set: its highest-ranked tokens, `n - ceil(0.8 n) + 1` of them (the prefix-filter lemma: two sets whose Jaccard reaches t share a
    /// token among the first `n - ceil(t n) + 1` of each, in any one total order). Ranks are assigned here, so a probe and the retired block agree.
    [[nodiscard]] std::vector<std::uint32_t> prefixRanks(const Tokens& tokens)
    {
        std::vector<std::uint32_t> ranks;
        ranks.reserve(tokens.size());
        for (const Hash t : tokens) ranks.push_back(pool->rankOf(t));
        std::sort(ranks.begin(), ranks.end(), std::greater<>{});
        const std::size_t n = tokens.size();
        ranks.resize(n - (4 * n + 4) / 5 + 1);   // ceil(4n/5) in integers: kReviveJaccard is 4/5
        return ranks;
    }

    void addRetired(Hash key, Retired r)
    {
        bySignature.emplace(signatureKey(r.signature, r.name), key);
        if (r.tokens.size() >= kMinTokensToCompare) for (const std::uint32_t rank : prefixRanks(r.tokens)) postings[rank].push_back(key);
        unplacedCount += r.unplaced;
        retired.emplace(key, std::move(r));
    }

    void dropRetired(Hash key)
    {
        const auto it = retired.find(key);
        const Retired& r = it->second;
        const auto range = bySignature.equal_range(signatureKey(r.signature, r.name));
        for (auto b = range.first; b != range.second; ++b) if (b->second == key) { bySignature.erase(b); break; }
        if (r.tokens.size() >= kMinTokensToCompare)
            for (const std::uint32_t rank : prefixRanks(r.tokens)) {
                auto& list = postings[rank];
                list.erase(std::remove(list.begin(), list.end(), key), list.end());
                if (list.empty()) postings.erase(rank);
            }
        unplacedCount -= it->second.unplaced;
        retired.erase(it);
    }

    /// The retired id a new block brings back, or 0. The rule of the scan it replaces, in its order: a retired block with the same signature and name (the lowest
    /// id first), else the retired block of the highest Jaccard of at least 0.8 (the highest id among equals). Only retired blocks that can reach 0.8 are compared:
    /// those sharing a token with the probe's revive prefix, within the size bound `5 min >= 4 max` that J >= 4/5 implies.
    /// One an identity policy holds comes back only for its own declaration, in file order among identical ones; `sameDeclarationOnly` (a change of kinds)
    /// also takes one whose declaration left its file while held (a move).
    template <class TokensOf>
    [[nodiscard]] Hash reviveProbe(const LiveBlock& fresh, TokensOf&& tokensOf, bool samePathOnly, bool sameDeclarationOnly)
    {
        if (retired.empty()) return 0;
        Hash lowest = 0, first = 0;
        std::uint32_t firstLine = std::numeric_limits<std::uint32_t>::max();
        const auto range = bySignature.equal_range(signatureKey(fresh.signature, fresh.name));
        for (auto b = range.first; b != range.second; ++b) {
            const Retired& r = retired.at(b->second);
            if (r.path != fresh.path && (r.unplaced || (samePathOnly && !(sameDeclarationOnly && r.held)))) continue;
            if (r.signature != fresh.signature || r.name != fresh.name) continue;
            // From another file a name and signature are not enough (any `int main()`): the bodies must be alike, or the same where too small to compare.
            // An empty set is a body never read or with nothing in it: no evidence either way, so no match.
            if (r.path != fresh.path && (r.tokens.empty() || !(r.tokens == tokensOf() || jaccardOf(r.tokens, tokensOf()) >= kRenameJaccard))) continue;
            if (lowest == 0 || b->second < lowest) lowest = b->second;
            if (r.held && r.path == fresh.path && (r.line < firstLine || (r.line == firstLine && b->second < first))) {
                first = b->second;
                firstLine = r.line;
            }
        }
        if (first != 0) return first;
        if (lowest != 0 || sameDeclarationOnly) return lowest;
        const Tokens& tokens = tokensOf();
        if (tokens.size() < kMinTokensToCompare) return 0;
        std::vector<Hash> candidates;
        for (const std::uint32_t rank : prefixRanks(tokens)) {
            const auto p = postings.find(rank);
            if (p != postings.end()) candidates.insert(candidates.end(), p->second.begin(), p->second.end());
        }
        std::sort(candidates.begin(), candidates.end());
        candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());
        double best = kReviveJaccard;
        Hash pick = 0;
        for (const Hash key : candidates) {
            const Retired& r = retired.at(key);
            if ((r.held && r.unplaced) || ((samePathOnly || r.unplaced) && r.path != fresh.path)) continue;
            const std::size_t lo = std::min(r.tokens.size(), tokens.size()), hi = std::max(r.tokens.size(), tokens.size());
            if (5 * lo < 4 * hi) continue;
            ++stats.reviveCandidates;
            if (const double j = jaccardOf(r.tokens, tokens); j >= best) { best = j; pick = key; }
        }
        return pick;
    }
};

namespace {

/// A file's text as lines, fetched at most once per update (an owned copy when it came from a source: the next fetch may reuse the source's buffer).
struct FileLines
{
    std::string owned;
    std::vector<std::string_view> lines;
    bool ok = false;
};

}  // namespace

BlockIndex::BlockIndex() : BlockIndex(nullptr) {}
BlockIndex::BlockIndex(std::shared_ptr<const Languages> languages) : s_(std::make_unique<State>())
{
    s_->languages = std::move(languages);
}
BlockIndex::BlockIndex(const BlockIndex& other) : turn_(other.turn_), s_(std::make_unique<State>(*other.s_)) {}
BlockIndex::BlockIndex(BlockIndex&& other) noexcept = default;
BlockIndex& BlockIndex::operator=(const BlockIndex& other)
{
    if (this != &other) { turn_ = other.turn_; s_ = std::make_unique<State>(*other.s_); }
    return *this;
}
BlockIndex& BlockIndex::operator=(BlockIndex&& other) noexcept = default;
BlockIndex::~BlockIndex() = default;

std::uint64_t BlockIndex::textId(std::string_view text) { return hashView(text, 0x7E47); }

void BlockIndex::setBirthRevision(std::string_view revision) { s_->birthRevision = std::string{revision}; }

void BlockIndex::setTextSource(const TextSource* source)
{
    s_->source = source;
    if (source != nullptr) for (auto& f : s_->files) { f.retainedText.clear(); f.retainedText.shrink_to_fit(); }
}

BlockIndexStats BlockIndex::stats() const { return s_->stats; }
std::size_t BlockIndex::liveCount() const { return s_->liveBlocks; }
std::size_t BlockIndex::retiredCount() const { return s_->retired.size() - s_->unplacedCount; }

void BlockIndex::setLanguages(std::shared_ptr<const Languages> languages)
{
    if (s_->languages == languages) return;
    s_->languages = std::move(languages);
    for (auto& file : s_->files) file.registryDirty = true;
}

const std::vector<OutlinerReconciliation>& BlockIndex::outlinerReconciliations() const
{
    return s_->reconciliations;
}

std::expected<void, std::string> BlockIndex::setIdentityPolicy(const IdentityPolicy& policy)
{
    State& S = *s_;
    if (auto valid = S.registry().validate(policy); !valid) return valid;
    if (identityPolicy() == policy) return {};
    if (policy.empty()) S.policy = 0;
    else {
        auto at = std::ranges::find_if(S.policies, [&](const auto& set) { return *set == policy; });
        if (at == S.policies.end()) {
            if (S.policies.size() == std::numeric_limits<std::uint16_t>::max()) return std::unexpected("identity: too many different policies");
            at = S.policies.insert(S.policies.end(), std::make_shared<const IdentityPolicy>(policy));
        }
        S.policy = static_cast<std::uint16_t>(at - S.policies.begin() + 1);
    }
    std::vector<std::uint32_t> affected;
    for (const auto& [path, f] : S.byPath)
        if (S.regrains(f)) affected.push_back(f);
    for (const std::uint32_t f : affected) {
        const auto text = S.fetch(f, S.files[f].textId);
        if (!text) continue;   // reconciled at its next update
        const std::string path{S.files[f].path}, current{*text};
        update(path, current);
    }
    return {};
}

const IdentityPolicy& BlockIndex::identityPolicy() const
{
    static const IdentityPolicy none;
    const auto* set = s_->policyAt(s_->policy);
    return set ? *set : none;
}

std::optional<OutlinerInfo> BlockIndex::outlinerOf(std::string_view path) const
{
    const auto found = s_->byPath.find(path);
    if (found == s_->byPath.end()) return std::nullopt;
    const auto& file = s_->files[found->second];
    if (file.outlinerId == 0) return std::nullopt;
    const auto& names = s_->outlinerNames[file.outlinerId - 1];
    return OutlinerInfo{names.language, names.provider, file.support};
}

std::string_view supportName(OutlineSupport support)
{
    return support == OutlineSupport::tree ? "tree" : support == OutlineSupport::legacy ? "legacy" : "none";
}

void countCoverage(Coverage& coverage, std::string_view path, const OutlinerInfo& outliner)
{
    if (outliner.support == OutlineSupport::tree) return;
    std::string_view extension;
    if (outliner.language.empty()) {
        const auto file = path.substr(path.find_last_of('/') + 1);
        const auto dot = file.rfind('.');
        if (dot != std::string_view::npos && dot > 0) extension = file.substr(dot);
    }
    ++coverage[{std::string(outliner.language), std::string(extension), std::string(outliner.provider), outliner.support}];
}

std::string coverageJson(const Coverage& coverage)
{
    json::Writer w;
    w.beginArray();
    for (const auto& [key, files] : coverage) {
        w.beginObject().kv("language", key.language);
        if (!key.extension.empty()) w.kv("extension", key.extension);
        w.kv("provider", key.provider).kv("support", supportName(key.support)).kv("files", static_cast<std::int64_t>(files)).endObject();
    }
    w.endArray();
    return std::string{w.view()};
}

namespace {

/// The positions of blocks sorted by one of their strings, then by position: the blocks of one key, in file order, from a single allocation.
class BlockKeys
{
public:
    struct Entry
    {
        std::string_view key;
        std::uint32_t position = 0;
        std::uint32_t births = 0;   ///< in the first entry of a run: how many of its key have been born
    };

    template <class Item, class Keep>
    BlockKeys(const std::vector<Item>& blocks, std::string_view Block::* key, Keep keep)
    {
        entries_.reserve(blocks.size());
        for (std::size_t i = 0; i < blocks.size(); ++i)
            if (keep(i)) entries_.push_back({blocks[i].*key, static_cast<std::uint32_t>(i), 0});
        std::ranges::sort(entries_, [](const Entry& a, const Entry& b) { return std::tie(a.key, a.position) < std::tie(b.key, b.position); });
    }
    template <class Item>
    BlockKeys(const std::vector<Item>& blocks, std::string_view Block::* key) : BlockKeys(blocks, key, [](std::size_t) { return true; }) {}

    [[nodiscard]] std::span<const Entry> of(std::string_view key) const
    {
        const auto found = std::ranges::equal_range(entries_, key, {}, &Entry::key);
        return {found.begin(), found.end()};
    }
    /// The count of births of `key`, which is one of the keys indexed.
    [[nodiscard]] std::uint32_t& births(std::string_view key) { return std::ranges::lower_bound(entries_, key, {}, &Entry::key)->births; }

private:
    std::vector<Entry> entries_;
};

}  // namespace

std::expected<IdentityPolicy, std::string> parseIdentityPolicy(std::string_view json)
{
    simdjson::dom::parser parser;
    simdjson::dom::object object;
    if (parser.parse(json.data(), json.size()).get(object) != simdjson::SUCCESS) return std::unexpected("identity: expected an object by language");
    IdentityPolicy policy;
    for (const auto field : object) {
        const std::string language{field.key};
        const auto refuse = [&](std::string_view why) { return std::unexpected("identity." + language + ": " + std::string(why)); };
        const auto readKinds = [&](simdjson::dom::element value) {
            simdjson::dom::array list;
            if (value.get(list) != simdjson::SUCCESS) return false;
            auto& kinds = policy.kinds[language];
            kinds.clear();
            for (const auto item : list) {
                std::string_view kind;
                if (item.get(kind) != simdjson::SUCCESS) return false;
                kinds.emplace_back(kind);
            }
            std::ranges::sort(kinds);
            kinds.erase(std::ranges::unique(kinds).begin(), kinds.end());
            return true;
        };
        // A list of kinds, or an object that may also limit the depth: {"kinds": [...], "depth": 2}.
        simdjson::dom::object detail;
        if (field.value.get(detail) != simdjson::SUCCESS) {
            if (!readKinds(field.value)) return refuse("expected an array of kinds");
            continue;
        }
        for (const auto member : detail) {
            if (member.key == "kinds") {
                if (!readKinds(member.value)) return refuse("expected an array of kinds");
            } else if (member.key == "depth") {
                std::uint64_t depth = 0;
                if (member.value.get(depth) != simdjson::SUCCESS || depth == 0 || depth > std::numeric_limits<std::uint32_t>::max())
                    return refuse("depth is a whole number from 1");
                policy.depth[language] = static_cast<std::uint32_t>(depth);
            } else if (member.key == "docComments") {
                std::string_view where;
                if (member.value.get(where) != simdjson::SUCCESS || (where != "inside" && where != "outside")) return refuse("docComments is inside or outside");
                if (where == "outside") policy.docCommentsOutside.insert(language);
            } else return refuse("expected kinds, depth or docComments");
        }
    }
    return policy;
}

std::string identityPolicyJson(const IdentityPolicy& policy)
{
    std::set<std::string_view> languages;
    for (const auto& entry : policy.kinds) languages.insert(entry.first);
    for (const auto& entry : policy.depth) languages.insert(entry.first);
    for (const auto& language : policy.docCommentsOutside) languages.insert(language);
    json::Writer w;
    w.beginObject();
    for (const auto language : languages) {
        const auto kinds = policy.kinds.find(language);
        const auto depth = policy.depth.find(language);
        w.key(language);
        const auto writeList = [&] {
            w.beginArray();
            for (const auto& kind : kinds->second) w.str(kind);
            w.endArray();
        };
        const bool outside = policy.docCommentsOutside.contains(language);
        if (depth == policy.depth.end() && !outside) {
            writeList();
            continue;
        }
        w.beginObject();
        if (kinds != policy.kinds.end()) {
            w.key("kinds");
            writeList();
        }
        if (depth != policy.depth.end()) w.kv("depth", static_cast<std::int64_t>(depth->second));
        if (outside) w.kv("docComments", "outside");
        w.endObject();
    }
    w.endObject();
    return w.take();
}

void BlockIndex::update(std::span<const FileUpdate> changes, const std::function<void(std::size_t)>& updated)
{
    const auto one = [&](std::size_t i) {
        update(changes[i].path, std::string{changes[i].text.value_or(std::string_view{})});
        if (updated) updated(i);
    };
    for (std::size_t i = 0; i < changes.size(); ++i)
        if (!changes[i].text) one(i);
    // Measured after the removals: a path removed and written in one change grows from nothing.
    std::vector<std::pair<std::ptrdiff_t, std::size_t>> rest;
    for (std::size_t i = 0; i < changes.size(); ++i) {
        if (!changes[i].text) continue;
        const auto found = s_->byPath.find(std::string_view{changes[i].path});
        const std::size_t before = found == s_->byPath.end() ? 0 : s_->files[found->second].textSize;
        rest.emplace_back(static_cast<std::ptrdiff_t>(changes[i].text->size()) - static_cast<std::ptrdiff_t>(before), i);
    }
    std::ranges::stable_sort(rest, [&](const auto& a, const auto& b) { return a.first != b.first ? a.first < b.first : changes[a.second].path < changes[b.second].path; });
    for (const auto& [growth, i] : rest) one(i);
}

void BlockIndex::update(const std::string& path, const std::string& text)
{
    State& S = *s_;
    Pool& pool = *S.pool;
    const Hash tid = textId(text);

    std::uint32_t f;
    if (const auto found = S.byPath.find(std::string_view{path}); found != S.byPath.end()) f = found->second;
    else {
        f = static_cast<std::uint32_t>(S.files.size());
        FileState fs;
        fs.pathId = pool.intern(path);
        fs.path = pool.view(fs.pathId);
        S.files.push_back(std::move(fs));
        S.byPath.emplace(S.files.back().path, f);
    }
    const bool sameText = S.files[f].indexed && S.files[f].textId == tid && S.files[f].textSize == text.size();
    const bool regrain = S.regrains(f);
    if (sameText && !S.files[f].registryDirty && !regrain) return;
    const std::string_view pathView = S.files[f].path;
    const std::uint32_t pathId = S.files[f].pathId;
    const bool hadOld = S.files[f].indexed;
    const Hash oldTextId = S.files[f].textId;

    // ---- the new text's blocks ----
    const auto lines = splitViews(text);
    std::vector<LiveBlock> fresh;
    ++S.stats.parses;
    std::string scratch;
    const auto outline = S.registry().identityOutline(path, text, identityPolicy());
    auto& file = S.files[f];
    file.registryDirty = false;
    file.support = outline.support;
    const auto previous = file.outlinerId == 0 ? IndexedOutliner{} : S.outlinerNames[file.outlinerId - 1];
    const bool changedProvider = hadOld && (previous.provider != outline.provider || previous.language != outline.language);
    if (sameText && !changedProvider && !regrain) return;
    // Only the kinds that carry identity changed: the text and its reader did not, so nothing but the same declaration carries an id.
    const bool kindsOnly = regrain && sameText && !changedProvider;
    OutlinerReconciliation* migration = nullptr;
    std::vector<std::string_view> readBefore;
    if (changedProvider || regrain) {
        readBefore = S.languagesOf(f);
        S.reconciliations.push_back({path, outline.language, std::string(previous.provider), outline.provider, turn_, {}, {}, {}});
        migration = &S.reconciliations.back();
    }
    if (!hadOld || changedProvider) {
        if (!previous.provider.empty()) {
            const auto language = S.outliners.find(previous.language);
            const auto version = language->second.find(previous.provider);
            if (--version->second == 0) language->second.erase(version);
            if (language->second.empty()) S.outliners.erase(language);
        }
        const auto found = std::ranges::find_if(S.outlinerNames, [&](const IndexedOutliner& key) {
            return key.language == outline.language && key.provider == outline.provider;
        });
        file.outlinerId = static_cast<std::uint32_t>(found - S.outlinerNames.begin()) + 1;
        if (found == S.outlinerNames.end())
            S.outlinerNames.push_back({pool.internView(outline.language), pool.internView(outline.provider)});
        const auto& current = S.outlinerNames[file.outlinerId - 1];
        if (!current.provider.empty()) ++S.outliners[current.language][current.provider];
    }
    const auto count = [](auto&& self, const std::vector<OutlineNode>& nodes) -> std::size_t {
        std::size_t size = nodes.size();
        for (const auto& node : nodes) if (!node.children.empty()) size += self(self, node.children);
        return size;
    };
    fresh.reserve(count(count, outline.nodes));
    const auto add = [&](auto&& self, const OutlineNode& node) -> void {
        if (node.first < 1 || node.nameLine < node.first || node.last < node.nameLine ||
            static_cast<std::size_t>(node.last) > lines.size()) return;
        LiveBlock b;
        b.path = pathView;
        b.name = pool.internView(node.qualifiedName);
        if (!node.name.empty() && node.name != node.qualifiedName) {
            const auto offset = b.name.ends_with(node.name) ? b.name.size() - node.name.size() : kInternedLeaf;
            if (offset < kInternedLeaf) b.leafNameRef = static_cast<std::uint32_t>(offset);
            else {
                const auto alias = pool.intern(node.name);
                if (alias >= kInternedLeaf) throw std::length_error("block name pool exhausted");
                b.leafNameRef = alias | kInternedLeaf;
            }
        }
        b.first = node.first;
        b.last = node.last;
        b.sigLine = node.nameLine;
        collapseLines(lines, b.sigLine, b.sigLine, scratch);
        b.signature = pool.internView(scratch);
        for (int k = b.first; k <= b.last; ++k)
            if (k > b.sigLine || b.first == b.last) scanTokens(lines[static_cast<std::size_t>(k) - 1], [&](std::string_view t) { b.bloom.add(hashView(t, kTokenSeed)); });
        collapseLines(lines, b.first, b.last, scratch);
        b.bodyHash = hashView(scratch);
        fresh.push_back(std::move(b));
        for (const auto& child : node.children) self(self, child);
    };
    for (const auto& node : outline.nodes) add(add, node);
    std::vector<std::string_view> regions;
    for (const auto& region : outline.embedded)
        if (region.identities && !region.provider.empty() && std::ranges::find(regions, std::string_view(region.language)) == regions.end())
            regions.push_back(pool.internView(region.language));
    if (!regions.empty()) S.regions.insert_or_assign(f, std::move(regions));
    else S.regions.erase(f);
    if (migration) {
        auto read = S.languagesOf(f);
        for (const auto language : readBefore)
            if (std::ranges::find(read, language) == read.end()) read.push_back(language);
        S.changedKinds(read, S.policyAt(file.policy), S.policyAt(S.policy), &*migration);
    }
    file.policy = S.policy;

    std::vector<LiveBlock> old = std::move(S.files[f].blocks);
    S.files[f].blocks.clear();

    // Text read back by a rule, once per update: the old text of this file, and the current text of any other a merge candidate lives in.
    std::unordered_map<std::uint32_t, FileLines> fetched;
    const auto load = [&](std::uint32_t file, Hash id) -> const FileLines& {
        auto [it, inserted] = fetched.try_emplace(file);
        if (inserted) {
            if (const auto t = S.fetch(file, id)) {
                if (S.source != nullptr) { it->second.owned.assign(*t); it->second.lines = splitViews(it->second.owned); }   // the source may reuse its buffer
                else it->second.lines = splitViews(*t);   // the retained text stays put until the end of this update
                it->second.ok = true;
            }
        }
        return it->second;
    };
    const auto linesOfOld = [&]() -> const FileLines& {
        if (!hadOld) return fetched.try_emplace(f).first->second;
        return load(f, oldTextId);
    };
    std::vector<Tokens> freshTokens(fresh.size());
    std::vector<char> freshReady(fresh.size(), 0);
    const std::vector<LiveBlock>* freshBlocks = &fresh;   // the new blocks, wherever they stand (moved into the file's state below)
    const auto tokF = [&](std::size_t n) -> const Tokens& {
        if (!freshReady[n]) { freshTokens[n] = tokensOfBlock(lines, (*freshBlocks)[n]); freshReady[n] = 1; }
        return freshTokens[n];
    };
    std::vector<Tokens> oldTokens(old.size());
    bool oldReady = false;
    std::vector<bool> used(old.size(), false);
    const auto ensureOldTokens = [&] {   // the tokens of the old blocks no rule has matched yet, from the old text
        if (oldReady) return;
        oldReady = true;
        const FileLines& fl = linesOfOld();
        if (!fl.ok) return;
        for (std::size_t o = 0; o < old.size(); ++o) if (!used[o]) oldTokens[o] = tokensOfBlock(fl.lines, old[o]);
    };

    const auto same = [](std::string_view a, std::string_view b) { return a.data() == b.data() && a.size() == b.size(); };   // interned: identical text is the same bytes
    std::vector<int> match(fresh.size(), -1);   // index into `old`
    std::vector<Carry> how(fresh.size(), Carry::added);
    const auto take = [&](std::size_t n, std::size_t o, Carry c) { match[n] = static_cast<int>(o); used[o] = true; how[n] = c; };
    const auto comparable = [&](std::size_t n, std::size_t o) {
        return !changedProvider || !sameText || (old[o].first <= fresh[n].last && fresh[n].first <= old[o].last);
    };
    // Old blocks by signature and by name, in file order, so that a file of thousands of blocks is not compared pair by pair.
    const BlockKeys oldBySignature(old, &LiveBlock::signature), oldByName(old, &LiveBlock::name);
    // Takes the first block of `candidates` that is free and passes `fits`.
    const auto takeFirst = [&](std::size_t n, std::span<const BlockKeys::Entry> candidates, const auto& fits) {
        for (const auto& [key, o, births] : candidates)
            if (!used[o] && fits(o)) { take(n, o, Carry::kept); return; }
    };
    // The unchanged declaration line disambiguates identical signatures during a provider-only migration.
    if ((changedProvider || kindsOnly) && sameText) {
        for (std::size_t n = 0; n < fresh.size(); ++n)
            takeFirst(n, oldBySignature.of(fresh[n].signature), [&](std::size_t o) {
                return old[o].sigLine == fresh[n].sigLine && (!kindsOnly || same(old[o].name, fresh[n].name));
            });
    }
    // Across a change of reader with an edit, a declaration line that is one block's on each side is that block, however the new reader qualifies it.
    if (changedProvider && !sameText) {
        const BlockKeys written(fresh, &LiveBlock::signature);
        for (std::size_t n = 0; n < fresh.size(); ++n) {
            const auto candidates = oldBySignature.of(fresh[n].signature);
            if (candidates.size() == 1 && written.of(fresh[n].signature).size() == 1) take(n, candidates.front().position, Carry::kept);
        }
    }
    // 1. the same signature and name (rules 1 to 3 pair blocks an edit changed, so a change of kinds alone uses none)
    for (std::size_t n = 0; n < fresh.size() && !kindsOnly; ++n) {
        if (match[n] >= 0) continue;
        takeFirst(n, oldByName.of(fresh[n].name), [&](std::size_t o) { return comparable(n, o) && same(old[o].signature, fresh[n].signature); });
    }
    // 2. the same name, unique on both sides (a name taken here has no other unmatched block, so the count made before holds)
    if (!old.empty() && !kindsOnly) {
        const BlockKeys unmatched(fresh, &LiveBlock::name, [&](std::size_t n) { return match[n] < 0; });
        for (std::size_t n = 0; n < fresh.size(); ++n) {
            if (match[n] >= 0 || unmatched.of(fresh[n].name).size() != 1) continue;
            int oldCount = 0;
            std::size_t at = 0;
            for (const auto& [key, o, births] : oldByName.of(fresh[n].name))
                if (!used[o] && comparable(n, o)) { ++oldCount; at = o; }
            if (oldCount == 1) take(n, at, Carry::resigned);
        }
    }
    // 3. a similar body: the best pairs first (only when both sides have a block left: the old text is read only then)
    const auto anyLeft = [&](const std::vector<bool>& u) { return std::find(u.begin(), u.end(), false) != u.end(); };
    if (!kindsOnly && anyLeft(used) && std::find(match.begin(), match.end(), -1) != match.end()) {
        ensureOldTokens();
        while (true) {
            double best = kRenameJaccard;
            int bn = -1, bo = -1;
            for (std::size_t n = 0; n < fresh.size(); ++n) {
                if (match[n] >= 0) continue;
                for (std::size_t o = 0; o < old.size(); ++o) {
                    if (used[o] || !comparable(n, o)) continue;
                    if (const double j = jaccardOf(oldTokens[o], tokF(n)); j >= best) { best = j; bn = static_cast<int>(n); bo = static_cast<int>(o); }
                }
            }
            if (bn < 0) break;
            take(static_cast<std::size_t>(bn), static_cast<std::size_t>(bo), Carry::renamed);
        }
    }

    const std::int32_t turn = turn_;
    const auto event = [&](Carry carry, Hash id, std::uint32_t nameId, std::uint8_t detailKind, Hash detail) {
        S.events.push_back(Ev{id, detail, pathId, nameId, turn, carry, detailKind});
    };
    std::vector<Hash> keys(fresh.size(), 0);
    BlockKeys bySignature(fresh, &LiveBlock::signature);   // counts births: the ordinal of A16 is the identical ones born before
    for (std::size_t n = 0; n < fresh.size(); ++n) {
        if (match[n] >= 0) {
            const LiveBlock& o = old[static_cast<std::size_t>(match[n])];
            keys[n] = idKey(o.id);
            fresh[n].id = o.id;
            if (migration) migration->carried.push_back(o.id);
            const bool edited = o.bodyHash != fresh[n].bodyHash;
            if (how[n] != Carry::kept || edited) {
                const std::string_view detail = how[n] == Carry::renamed ? o.name : how[n] == Carry::resigned ? o.signature : std::string_view{"edited"};
                event(how[n], keys[n], pool.intern(fresh[n].name), 1, pool.intern(detail));
            }
            continue;
        }
        // 4. a retired id comes back: the same signature, or a near-identical body (deleted and written again; moved from another file)
        if (const Hash revive = S.reviveProbe(fresh[n], [&]() -> const Tokens& { return tokF(n); }, changedProvider || kindsOnly, kindsOnly); revive != 0) {
            const std::string_view from = S.retired.at(revive).path;
            keys[n] = revive;
            fresh[n].id = idText(revive);
            if (migration) migration->carried.push_back(fresh[n].id);
            event(Carry::revived, revive, pool.intern(fresh[n].name), 1, pool.intern(from));
            S.dropRetired(revive);
            S.live.put(revive, f, static_cast<std::uint32_t>(n));
            continue;
        }
        // 5. a block not seen before: its birth id (A16), a hash of the revision it was born in, its path, its signature and the ordinal among identical births
        const Hash base = hashView(fresh[n].signature, hashView(pathView, S.birthRevision.empty() ? mix64(static_cast<Hash>(turn) ^ 0xA16) : hashView(S.birthRevision, 0xA16)));
        Hash ordinal = bySignature.births(fresh[n].signature)++;
        Hash key;
        for (;; ++ordinal) {   // a clash (48 bits) takes the next ordinal: deterministic as well
            key = mix64(base ^ (ordinal * kMul)) & kIdMask;
            if (key != 0 && S.live.find(key) == nullptr && S.retired.find(key) == S.retired.end()) break;
        }
        S.live.put(key, f, static_cast<std::uint32_t>(n));   // taken now, so a later birth of this update cannot choose it
        keys[n] = key;
        fresh[n].id = idText(key);
        if (migration) migration->added.push_back(fresh[n].id);
        event(Carry::added, key, pool.intern(fresh[n].name), 0, 0);
    }

    if (anyLeft(used)) ensureOldTokens();   // while the file still names its old text (a retained text is found by its content id)

    // The new blocks are live; the old ones' keys leave the table first (a carried id is put back at its new position).
    for (const LiveBlock& o : old) S.live.erase(idKey(o.id));
    S.liveBlocks -= old.size();
    S.files[f].blocks = std::move(fresh);
    std::vector<LiveBlock>& blocks = S.files[f].blocks;
    freshBlocks = &blocks;
    for (std::size_t n = 0; n < blocks.size(); ++n) S.live.put(keys[n], f, static_cast<std::uint32_t>(n));
    S.liveBlocks += blocks.size();
    S.files[f].textId = tid;
    S.files[f].textSize = text.size();
    S.files[f].indexed = true;

    // The lines of the new text that no block of it declares.
    const auto unclaimedLines = [&] {
        std::set<std::string, std::less<>> unclaimed;
        for (int k = 1; k <= static_cast<int>(lines.size()); ++k) {
            collapseLines(lines, k, k, scratch);
            unclaimed.insert(scratch);
        }
        for (const auto& b : blocks)
            if (const auto seen = unclaimed.find(b.signature); seen != unclaimed.end()) unclaimed.erase(seen);
        return unclaimed;
    };
    // A block held without a place (by an identity policy or a change of reader) is retired once its declaration is no longer written: removed, renamed or
    // moved, as a carried block would be.
    if (!sameText && S.unplacedCount != 0) {
        std::vector<std::pair<std::uint32_t, Hash>> held;   // by declaration line
        for (const auto& [key, r] : S.retired)
            if (r.unplaced && r.path == pathView) held.emplace_back(r.line, key);
        if (!held.empty()) {
            std::ranges::sort(held);
            // Counted, not only found: of two identical declarations one may be gone.
            std::map<std::string, std::size_t, std::less<>> written;
            for (int k = 1; k <= static_cast<int>(lines.size()); ++k) {
                collapseLines(lines, k, k, scratch);
                ++written[scratch];
            }
            for (const auto& b : blocks)
                if (const auto seen = written.find(b.signature); seen != written.end() && seen->second != 0) --seen->second;
            for (const auto& [line, key] : held) {
                Retired& r = S.retired.at(key);
                if (const auto seen = written.find(r.signature); seen != written.end() && seen->second != 0) {
                    --seen->second;
                    continue;
                }
                r.unplaced = false;
                --S.unplacedCount;
                event(Carry::retired, key, pool.intern(r.name), 0, 0);
            }
        }
    }

    // Old blocks left over are retired; one whose body now mostly lives in a single live block was merged into it.
    if (anyLeft(used)) {
        ensureOldTokens();
        // Across a change of reader, a block whose declaration is still written and that no new block has was lost by the reader, not removed by the
        // edit: held, not retired.
        std::set<std::string, std::less<>> written;
        if (migration && !sameText) written = unclaimedLines();
        for (std::size_t o = 0; o < old.size(); ++o) {
            if (used[o]) continue;
            if (migration && (sameText || written.contains(old[o].signature))) {
                migration->unplaced.push_back(old[o].id);
                S.addRetired(idKey(old[o].id), Retired{old[o].path, old[o].name, old[o].signature, 0, true, regrain && !changedProvider,
                                                       static_cast<std::uint32_t>(old[o].sigLine), std::move(oldTokens[o])});
                continue;
            }
            Hash into = 0;
            const Tokens& body = oldTokens[o];
            if (body.size() >= kMinTokensToCompare) {
                double best = kMergeContainment;
                const std::size_t need = leastOverlap(body.size(), kMergeContainment);
                const std::size_t slack = body.size() - need;   // misses a candidate may show and still qualify
                for (const auto& [p, fileIndex] : S.byPath) {
                    for (std::size_t k = 0; k < S.files[fileIndex].blocks.size(); ++k) {
                        const LiveBlock& b = S.files[fileIndex].blocks[k];
                        std::size_t misses = 0;
                        for (const Hash t : body) if (!b.bloom.has(t) && ++misses > slack) break;
                        if (misses > slack) continue;
                        ++S.stats.mergeCandidates;
                        const Tokens* theirs;
                        Tokens local;
                        if (fileIndex == f) theirs = &tokF(k);
                        else {
                            const FileLines& theirLines = load(fileIndex, S.files[fileIndex].textId);
                            if (!theirLines.ok) continue;   // text not available: unknown, so not a merge target
                            local = tokensOfBlock(theirLines.lines, b);
                            theirs = &local;
                        }
                        if (const double c = containmentOf(body, *theirs); c >= best) { best = c; into = idKey(b.id); }
                    }
                }
            }
            const Hash key = idKey(old[o].id);
            event(into == 0 ? Carry::retired : Carry::merged, key, pool.intern(old[o].name), into == 0 ? std::uint8_t{0} : std::uint8_t{2}, into);
            S.addRetired(key, Retired{old[o].path, old[o].name, old[o].signature, into, false, false, 0, std::move(oldTokens[o])});
        }
    }
    if (S.source == nullptr) S.files[f].retainedText = text;
}

std::string_view BlockIndex::leafName(std::string_view id) const
{
    const auto* slot = s_->live.find(idKey(id));
    if (!slot) return {};
    const auto& block = s_->files[slot->file].blocks[slot->pos];
    return block.localName(*s_->pool);
}

const Block* BlockIndex::resolve(const std::string& id) const
{
    Hash at = idKey(id);
    // A chain ends at a live block or an orphan; the bound is every retired id, so no chain is cut short.
    for (std::size_t hops = 0; hops <= s_->retired.size() && at != 0; ++hops) {
        if (const auto* slot = s_->live.find(at)) return &s_->files[slot->file].blocks[slot->pos];
        const auto r = s_->retired.find(at);
        if (r == s_->retired.end()) return nullptr;
        at = r->second.mergedInto;
    }
    return nullptr;
}

bool BlockIndex::unplaced(const std::string& id) const
{
    // An id that was merged into a block is unplaced when that block is.
    Hash at = idKey(id);
    for (std::size_t hops = 0; hops <= s_->retired.size() && at != 0 && s_->live.find(at) == nullptr; ++hops) {
        const auto r = s_->retired.find(at);
        if (r == s_->retired.end()) return false;
        if (r->second.unplaced) return true;
        at = r->second.mergedInto;
    }
    return false;
}

const Block* BlockIndex::at(const std::string& path, int line) const
{
    const auto it = s_->byPath.find(std::string_view{path});
    if (it == s_->byPath.end()) return nullptr;
    const Block* closest = nullptr;
    for (const auto& b : s_->files[it->second].blocks) {
        if (b.first > line) break;
        if (line <= b.last && (!closest || b.last - b.first < closest->last - closest->first)) closest = &b;
    }
    return closest;
}

std::vector<const Block*> BlockIndex::blocks(const std::string& path) const
{
    std::vector<const Block*> out;
    if (const auto it = s_->byPath.find(std::string_view{path}); it != s_->byPath.end()) for (const auto& b : s_->files[it->second].blocks) out.push_back(&b);
    return out;
}

std::vector<const Block*> BlockIndex::all() const
{
    std::vector<const Block*> out;
    out.reserve(s_->liveBlocks);
    for (const auto& [p, fileIndex] : s_->byPath) for (const auto& b : s_->files[fileIndex].blocks) out.push_back(&b);
    return out;
}

std::vector<std::string> BlockIndex::named(std::string_view name, std::string_view path) const
{
    std::vector<std::string> ids;
    const auto collect = [&](std::uint32_t fileIndex) {
        for (const auto& block : s_->files[fileIndex].blocks)
            if (block.name == name || (block.leafNameRef != 0 && block.localName(*s_->pool) == name))
                ids.push_back(block.id);
    };
    if (path.empty()) {
        for (const auto& [_, fileIndex] : s_->byPath) collect(fileIndex);
    } else if (const auto file = s_->byPath.find(path); file != s_->byPath.end()) {
        collect(file->second);
    }
    return ids;
}

std::vector<std::set<std::string>> BlockIndex::literals(const std::string& path) const
{
    std::vector<std::set<std::string>> out;
    const auto it = s_->byPath.find(std::string_view{path});
    if (it == s_->byPath.end()) return out;
    State& S = *s_;   // the fetch counts itself; the index is otherwise untouched
    const FileState& fs = S.files[it->second];
    out.resize(fs.blocks.size());
    const auto text = S.fetch(it->second, fs.textId);
    if (!text) return out;
    const auto lines = splitViews(*text);
    for (std::size_t n = 0; n < fs.blocks.size(); ++n) {
        const LiveBlock& b = fs.blocks[n];
        for (int k = std::max(1, b.first); k <= b.last && static_cast<std::size_t>(k) <= lines.size(); ++k)
            if (k > b.sigLine || b.first == b.last) scanLiterals(lines[static_cast<std::size_t>(k) - 1], out[n]);
    }
    return out;
}

BlockEvent BlockIndex::eventAt(std::size_t i) const
{
    const Ev& e = s_->events[i];
    const Pool& pool = *s_->pool;
    BlockEvent out;
    out.carry = e.carry;
    out.id = idText(e.id);
    out.path = std::string{pool.view(e.path)};
    out.name = std::string{pool.view(e.name)};
    out.detail = e.detailKind == 1 ? std::string{pool.view(static_cast<std::uint32_t>(e.detail))} : e.detailKind == 2 ? idText(e.detail) : std::string{};
    out.turn = e.turn;
    return out;
}

std::size_t BlockIndex::eventCount() const { return s_->events.size(); }

BlockEvent EventLog::iterator::operator*() const { return x_->eventAt(i_); }
std::size_t EventLog::size() const { return x_->eventCount(); }
BlockEvent EventLog::operator[](std::size_t i) const { return x_->eventAt(i); }
std::vector<BlockEvent> EventLog::from(std::size_t from) const
{
    std::vector<BlockEvent> out;
    for (std::size_t i = from; i < size(); ++i) out.push_back(x_->eventAt(i));
    return out;
}

void BlockIndex::writeRetired(json::Writer& w) const
{
    w.beginArray();
    char id[13], into[13];
    for (const auto& [key, r] : s_->retired) {
        if (r.unplaced) continue;
        idChars(key, id);
        w.beginObject().key("id").strPlain(std::string_view{id, 13}).key("path").str(r.path).key("name").str(r.name);
        if (r.mergedInto == 0) w.kv("mergedInto", std::string_view{});
        else { idChars(r.mergedInto, into); w.kv("mergedInto", std::string_view{into, 13}); }
        w.endObject();
    }
    w.endArray();
}

namespace {

/// One logged event, written from its compact record without building a `BlockEvent`.
void writeEv(json::Writer& w, const Ev& e, const Pool& pool, const std::vector<HunkSpan>* hunks = nullptr)
{
    char id[13], into[13];
    idChars(e.id, id);
    std::string_view detail;
    if (e.detailKind == 1) detail = pool.view(static_cast<std::uint32_t>(e.detail));
    else if (e.detailKind == 2) { idChars(e.detail, into); detail = std::string_view{into, 13}; }
    projection::writeBlockEventParts(w, e.turn, carryName(e.carry), std::string_view{id, 13}, pool.view(e.path), pool.view(e.name), detail, hunks);
}

}  // namespace

void BlockIndex::writeEventJson(json::Writer& w, std::size_t i) const { writeEv(w, s_->events[i], *s_->pool); }

void projection::writeIndexEvent(json::Writer& w, const BlockIndex& index, std::size_t i) { index.writeEventJson(w, i); }

void BlockIndex::writeJsonMembers(json::Writer& w, std::size_t eventsFrom, const std::map<std::string, std::vector<HunkSpan>>* blockHunks, int hunkTurn, const Coverage* coverage) const
{
    w.key("index").beginObject().key("outliners").beginObject();
    for (const auto& [language, versions] : s_->outliners) {
        w.key(language).beginArray();
        for (const auto& [version, count] : versions) w.str(version);
        w.endArray();
    }
    w.endObject();
    const auto writeKinds = [&](std::string_view key, const auto& kinds) {
        w.key(key).beginObject();
        for (const auto& [language, list] : kinds) {
            w.key(std::string_view(language)).beginArray();
            for (const auto& kind : list) w.str(kind);
            w.endArray();
        }
        w.endObject();
    };
    const auto writeDepths = [&](std::string_view key, const auto& depths) {
        w.key(key).beginObject();
        for (const auto& [language, depth] : depths) w.kv(std::string_view(language), static_cast<std::int64_t>(depth));
        w.endObject();
    };
    // Written when the document sets a policy; without one, what carries identity is what the outliners above say.
    if (const auto* set = s_->policyAt(s_->policy)) {
        std::map<std::string_view, std::vector<std::string>> carried;
        for (const auto& [path, f] : s_->byPath)
            for (const auto language : s_->languagesOf(f))
                if (!carried.contains(language)) carried.emplace(language, s_->registry().identityKinds(language, *set));
        writeKinds("identity", carried);
        std::map<std::string_view, std::uint32_t> limits;
        for (const auto& [language, kinds] : carried)
            if (const auto limit = set->depth.find(language); limit != set->depth.end()) limits.emplace(language, limit->second);
        if (!limits.empty()) writeDepths("identityDepth", limits);
        std::map<std::string_view, std::string> outside;
        for (const auto& [language, kinds] : carried)
            if (set->docCommentsOutside.contains(language)) outside.emplace(language, "outside");
        if (!outside.empty()) {
            w.key("identityDocComments").beginObject();
            for (const auto& [language, where] : outside) w.kv(language, where);
            w.endObject();
        }
    }
    w.key("reconciliations").beginArray();
    const auto writeIDs = [&](std::string_view key, const auto& ids) {
        w.key(key).beginArray();
        for (const auto& id : ids) w.str(id);
        w.endArray();
    };
    for (const auto& migration : s_->reconciliations) {
        w.beginObject().kv("path", migration.path).kv("language", migration.language)
         .kv("from", migration.from).kv("to", migration.to).kv("turn", migration.turn);
        writeIDs("carried", migration.carried);
        writeIDs("added", migration.added);
        writeIDs("unplaced", migration.unplaced);
        if (!migration.identityTo.empty()) {
            writeKinds("identityFrom", migration.identityFrom);
            writeKinds("identityTo", migration.identityTo);
            if (!migration.depthFrom.empty()) writeDepths("identityDepthFrom", migration.depthFrom);
            if (!migration.depthTo.empty()) writeDepths("identityDepthTo", migration.depthTo);
            if (!migration.docCommentsTo.empty()) {
                w.key("identityDocComments").beginObject();
                for (const auto& [language, where] : migration.docCommentsTo) w.kv(std::string_view(language), where);
                w.endObject();
            }
        }
        w.endObject();
    }
    w.endArray();
    if (coverage != nullptr && !coverage->empty()) w.kvRaw("coverage", coverageJson(*coverage));
    w.endObject().key("blocks").beginArray();
    for (const auto& [p, fileIndex] : s_->byPath) for (const Block& b : s_->files[fileIndex].blocks) projection::writeBlock(w, b);
    w.endArray().key("retired");
    writeRetired(w);
    w.kv("eventsFrom", static_cast<std::int64_t>(eventsFrom));
    w.key("events").beginArray();
    for (std::size_t i = std::min(eventsFrom, s_->events.size()); i < s_->events.size(); ++i) {
        const Ev& e = s_->events[i];
        const std::vector<HunkSpan>* spans = nullptr;
        if (blockHunks != nullptr && !blockHunks->empty() && e.turn == hunkTurn) {   // the spans belong to the turn being written, never to an earlier one's events
            char id[13];
            idChars(e.id, id);
            if (const auto found = blockHunks->find(std::string{id, 13}); found != blockHunks->end()) spans = &found->second;
        }
        writeEv(w, e, *s_->pool, spans);
    }
    w.endArray();
}

std::size_t BlockIndex::jsonSizeHint(std::size_t eventsFrom) const
{
    // About 70 bytes of keys and punctuation plus the three strings of a block; about 90 plus the strings of an event; 60 per retired block.
    constexpr std::size_t kBlock = 80, kEvent = 110, kRetired = 70;
    std::size_t bytes = 64 + s_->retired.size() * kRetired;
    bytes += s_->liveBlocks * kBlock;
    bytes += (s_->events.size() - std::min(eventsFrom, s_->events.size())) * kEvent;
    return bytes;
}

std::vector<BlockEvent> blockHistory(const BlockIndex& index, const std::string& id)
{
    std::set<std::string> ids{id};
    const auto log = index.events();
    for (bool grew = true; grew;) {   // every id merged into one of these, transitively
        grew = false;
        for (const auto& e : log)
            if (e.carry == Carry::merged && ids.count(e.detail) && !ids.count(e.id)) { ids.insert(e.id); grew = true; }
    }
    std::vector<BlockEvent> out;
    for (const auto& e : log) if (ids.count(e.id)) out.push_back(e);
    return out;
}

namespace projection {

void writeBlock(json::Writer& w, const Block& b)
{
    w.beginObject();
    writeBlockMembers(w, b);
    w.endObject();
}

void writeBlockMembers(json::Writer& w, const Block& b)
{
    // The id is hex by construction (idChars): written without the escaper. The three strings are interned text and may hold anything.
    w.key("id").strPlain(b.id).key("path").str(b.path).key("name").str(b.name).key("signature").str(b.signature).key("first").num(static_cast<std::int64_t>(b.first))
        .key("last").num(static_cast<std::int64_t>(b.last));
}

void writeBlockEvent(json::Writer& w, const BlockEvent& e) { writeBlockEventParts(w, e.turn, carryName(e.carry), e.id, e.path, e.name, e.detail); }

void writeBlockEventParts(json::Writer& w, int turn, std::string_view carry, std::string_view id, std::string_view path, std::string_view name, std::string_view detail,
                          const std::vector<HunkSpan>* hunks)
{
    // carry names and ids are plain ASCII by construction; a detail may be an interned string (any text) or an id.
    w.beginObject().key("turn").num(static_cast<std::int64_t>(turn)).key("carry").strPlain(carry).key("id").strPlain(id).key("path").str(path).key("name").str(name)
        .key("detail").str(detail);
    if (hunks != nullptr && !hunks->empty()) {
        w.key("hunks").beginArray();
        for (const HunkSpan& h : *hunks)
            w.beginArray().num(static_cast<std::int64_t>(h.oldStart)).num(static_cast<std::int64_t>(h.oldLen)).num(static_cast<std::int64_t>(h.newStart))
                .num(static_cast<std::int64_t>(h.newLen)).endArray();
        w.endArray();
    }
    w.endObject();
}

}  // namespace projection

}  // namespace sub0canvas
