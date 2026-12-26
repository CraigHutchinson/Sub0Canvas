#include "sub0canvas/virtual_blocks.hpp"

#include "anchor_json.hpp"
#include "json_util.hpp"
#include "scan.hpp"
#include "store_json.hpp"
#include "sub0canvas/anchor.hpp"
#include "sub0canvas/block_index.hpp"
#include "sub0canvas/content_id.hpp"
#include "sub0canvas/resolver.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <initializer_list>
#include <optional>

namespace sub0canvas {
namespace {

constexpr std::string_view kRegionPut = "region.put@1", kRegionDrop = "region.drop@1";
constexpr std::string_view kScratchCreate = "scratch.create@1", kScratchWrite = "scratch.write@1", kScratchState = "scratch.state@1";
constexpr std::string_view kStates[] = {"open", "ready", "integrated", "discarded"};

struct Anchored { SourceAnchor first, last; };

struct VirtualState
{
    std::map<std::string, std::map<std::string, Anchored, std::less<>>, std::less<>> regions;   ///< by path, then name
    std::map<std::string, ScratchBlock, std::less<>> scratch;
};

const VirtualState* stateOf(const Store& store) { return store.state().extIf<VirtualState>(); }

/// The members of a payload, each given to `member`; false (and increments `s.skipped`) when it is not an object.
template <class F> bool readMembers(StoreState& s, const Event& event, F member)
{
    return readPayload(s, event, [&](simdjson::ondemand::object& object) {
        for (auto field : object) {
            const std::string_view key = json::keyOf(field);
            auto value = field.value();
            member(key, value);
        }
    });
}

bool goodName(std::string_view name)
{
    return !name.empty() && name.size() <= 128 &&
           std::ranges::all_of(name, [](unsigned char c) { return std::isalnum(c) || c == '.' || c == '_' || c == '-'; });
}

/// The store takes no text that is not UTF-8: said, rather than a call that appears to have worked.
bool utf8(std::initializer_list<std::string_view> texts)
{
    return std::ranges::all_of(texts, json::validUtf8);
}

/// Who else holds a write claim on `block` or a part of it, as the refusal says it.
std::optional<std::string> heldByAnother(const Store& store, const std::string& block, Instant now)
{
    const std::string path = std::string(kScratchPrefix) + block;
    for (const Claim& claim : liveClaims(store, now))
        if (claim.path == path && claim.mode == "write" && claim.holder != store.writer())
            return std::format("{} is held by {}/{} until {}", claim.target, claim.holder.ns, claim.holder.writer, claim.expires);
    return std::nullopt;
}

/// A scratch block's card on one line (R-FOLD-33): who made it, what it is to hold and why, and how what it declares differs from what it promised.
std::string cardLine(const ScratchCard& card)
{
    const auto brief = [](std::string text) { return scan::excerpt(scan::singleLine(std::move(text)), 120); };
    const auto listed = [&](const std::vector<std::string>& names) {
        std::string out;
        for (std::size_t i = 0; i < names.size() && i < 8; ++i) out += (i ? ", " : "") + brief(names[i]);
        if (names.size() > 8) out += std::format(", +{} more", names.size() - 8);
        return out;
    };
    const ScratchBlock& block = *card.block;
    std::string out = std::format("(scratch block {}, {}, by {}/{}: {}; why: {}", brief(block.name), toString(block.state), block.by.ns, block.by.writer, brief(block.what), brief(block.why));
    if (!block.where.empty()) out += "; for " + brief(block.where);
    if (!card.missing.empty()) out += "; promised, not declared: " + listed(card.missing);
    if (!card.unpromised.empty()) out += "; declared, not promised: " + listed(card.unpromised);
    return out + ")";
}

}  // namespace

std::string_view toString(ScratchState state) { return kStates[static_cast<std::size_t>(state)]; }

bool registerVirtualBlockReducers(ReducerRegistry& registry)
{
    bool ok = registry.add(std::string{kRegionPut}, [](StoreState& s, const Event& e) {
        std::string name;
        Anchored range;
        if (!readMembers(s, e, [&](std::string_view key, auto& value) {
                if (key == "name") name = json::toString(value);
                else if (key == "first") readAnchor(value.value(), range.first);
                else if (key == "last") readAnchor(value.value(), range.last);
            })) return;
        s.ext<VirtualState>().regions[e.subject][name] = std::move(range);
    });
    ok &= registry.add(std::string{kRegionDrop}, [](StoreState& s, const Event& e) {
        std::string name;
        if (!readMembers(s, e, [&](std::string_view key, auto& value) { if (key == "name") name = json::toString(value); })) return;
        s.ext<VirtualState>().regions[e.subject].erase(name);
    });
    ok &= registry.add(std::string{kScratchCreate}, [](StoreState& s, const Event& e) {
        ScratchBlock block;
        block.name = e.subject;
        block.by = e.writer;
        block.at = e.lamport;
        if (!readMembers(s, e, [&](std::string_view key, auto& value) {
                if (key == "what") block.what = json::toString(value);
                else if (key == "why") block.why = json::toString(value);
                else if (key == "where") block.where = json::toString(value);
                else if (key == "base") block.base = json::toString(value);
                else if (key == "promises") json::readStrings(value.get_array(), [&](std::string n) { block.promises.push_back(std::move(n)); });
            })) return;
        s.ext<VirtualState>().scratch.try_emplace(e.subject, std::move(block));   // of two writers' creations, the first in merge order stands
    });
    const auto live = [](StoreState& s, const Event& e) -> ScratchBlock* {
        auto& blocks = s.ext<VirtualState>().scratch;
        const auto at = blocks.find(e.subject);
        if (at == blocks.end() || at->second.state >= ScratchState::integrated) return nullptr;
        return &at->second;
    };
    ok &= registry.add(std::string{kScratchWrite}, [live](StoreState& s, const Event& e) {
        ScratchBlock* block = live(s, e);
        if (!block) { ++s.skipped; return; }
        std::optional<std::string> text;
        if (!readMembers(s, e, [&](std::string_view key, auto& value) { if (key == "text") text = json::toString(value); })) return;
        if (text) block->text = std::move(*text);
    });
    ok &= registry.add(std::string{kScratchState}, [live](StoreState& s, const Event& e) {
        ScratchBlock* block = live(s, e);
        if (!block) { ++s.skipped; return; }
        std::optional<ScratchState> nextState;
        std::optional<std::string> wentTo;
        if (!readMembers(s, e, [&](std::string_view key, auto& value) {
                if (key == "state") {
                    const auto name = json::toString(value);
                    if (const auto at = std::ranges::find(kStates, name); at != std::end(kStates))
                        nextState = static_cast<ScratchState>(at - std::begin(kStates));
                } else if (key == "wentTo") wentTo = json::toString(value);
            })) return;
        if (nextState) block->state = *nextState;
        if (wentTo) block->wentTo = std::move(*wentTo);
    });
    return ok;
}

std::expected<void, std::string> putRegion(Store& store, const std::string& path, std::string_view text, const std::string& name, int first, int last)
{
    const auto lines = static_cast<int>(scan::splitViews(text).size());
    if (!goodName(name)) return std::unexpected("a region's name is letters, digits, '.', '_' and '-'");
    if (!utf8({path, text})) return std::unexpected("a region stands in UTF-8 text");
    if (first < 1 || last < first || last > lines) return std::unexpected(std::format("lines {}-{} are not a range of the {} lines of {}", first, last, lines, path));
    for (const auto& other : regionsIn(store, path, text))
        if (other.name != name && first <= other.last && last >= other.first && !(first >= other.first && last <= other.last) &&
            !(other.first >= first && other.last <= last))
            return std::unexpected(std::format("lines {}-{} cut across the region {} ({}-{})", first, last, other.name, other.first, other.last));
    const std::string revision = contentId(text);
    const auto anchored = [&](int line) {
        auto anchor = makeLineAnchor(path, revision, text, line);
        anchor.textId = revision;
        return anchor;
    };
    json::Writer w;
    w.beginObject().kv("name", name);
    w.key("first");
    writeAnchor(w, anchored(first));
    w.key("last");
    writeAnchor(w, anchored(last));
    w.endObject();
    (void)store.emit(std::string{kRegionPut}, path, w.take());
    return {};
}

std::expected<void, std::string> dropRegion(Store& store, const std::string& path, const std::string& name)
{
    const VirtualState* state = stateOf(store);
    const auto at = state ? state->regions.find(path) : decltype(state->regions.end()){};
    if (!state || at == state->regions.end() || !at->second.contains(name)) return std::unexpected(path + " has no region " + name);
    json::Writer w;
    w.beginObject().kv("name", name).endObject();
    (void)store.emit(std::string{kRegionDrop}, path, w.take());
    return {};
}

std::vector<FoldRegionSpan> regionsIn(const Store& store, const std::string& path, std::string_view text)
{
    std::vector<FoldRegionSpan> out;
    const VirtualState* state = stateOf(store);
    if (!state) return out;
    const auto at = state->regions.find(path);
    if (at == state->regions.end() || at->second.empty()) return out;
    const BlockIndex none;
    const std::string held(text);
    const CanvasDocument document(none, {{path, held}}, contentId(text));
    AnchorResolver resolver(document);
    for (const auto& [name, range] : at->second) {
        const Resolution first = resolver.resolve(range.first), last = resolver.resolve(range.last);
        if (first.outcome == Outcome::orphaned || last.outcome == Outcome::orphaned || last.line < first.line) continue;
        out.push_back({path, name, first.line, last.line});
    }
    std::ranges::sort(out, {}, [](const FoldRegionSpan& r) { return std::tuple(r.first, -r.last, r.name); });
    return out;
}

std::expected<void, std::string> createScratch(Store& store, const ScratchRequest& request)
{
    if (request.name.empty() || request.name.starts_with('/') || request.name.contains("..") || request.name.contains('#'))
        return std::unexpected("a scratch block is named as a relative path");
    if (request.what.empty() || request.why.empty()) return std::unexpected("say what the scratch block is to contain and why");
    if (findScratch(store, request.name)) return std::unexpected("there is a scratch block " + request.name + " already");
    if (!utf8({request.name, request.what, request.why, request.where, request.base}) ||
        !std::ranges::all_of(request.promises, [](const std::string& name) { return utf8({name}); }))
        return std::unexpected("a scratch block's record is UTF-8 text");
    json::Writer w;
    w.beginObject().kv("what", request.what).kv("why", request.why).kv("where", request.where).kv("base", request.base).key("promises").beginArray();
    for (const auto& name : request.promises) w.str(name);
    w.endArray().endObject();
    (void)store.emit(std::string{kScratchCreate}, request.name, w.take());
    return {};
}

std::expected<void, std::string> writeScratch(Store& store, const std::string& name, const std::string& text, Instant now)
{
    const ScratchBlock* block = findScratch(store, name);
    if (!block || block->state >= ScratchState::integrated) return std::unexpected("no open scratch block " + name);
    if (!utf8({text})) return std::unexpected("a scratch block holds UTF-8 text");
    if (const auto held = heldByAnother(store, name, now)) return std::unexpected(*held);
    json::Writer w;
    w.beginObject().kv("text", text).endObject();
    (void)store.emit(std::string{kScratchWrite}, name, w.take());
    return {};
}

std::expected<void, std::string> setScratchState(Store& store, const std::string& name, ScratchState state, Instant now, const std::string& wentTo)
{
    const ScratchBlock* block = findScratch(store, name);
    if (!block || block->state >= ScratchState::integrated) return std::unexpected("no open scratch block " + name);
    if (state == ScratchState::integrated && wentTo.empty()) return std::unexpected("say where the integrated content went");
    if (!utf8({wentTo})) return std::unexpected("where the content went is UTF-8 text");
    if (const auto held = heldByAnother(store, name, now)) return std::unexpected(*held);
    json::Writer w;
    w.beginObject().kv("state", toString(state)).kv("wentTo", wentTo).endObject();
    (void)store.emit(std::string{kScratchState}, name, w.take());
    return {};
}

const ScratchBlock* findScratch(const Store& store, std::string_view name)
{
    const VirtualState* state = stateOf(store);
    if (!state) return nullptr;
    const auto at = state->scratch.find(name);
    return at == state->scratch.end() ? nullptr : &at->second;
}

std::vector<const ScratchBlock*> scratchBlocks(const Store& store)
{
    std::vector<const ScratchBlock*> out;
    if (const VirtualState* state = stateOf(store))
        for (const auto& [name, block] : state->scratch) out.push_back(&block);
    return out;
}

ScratchCard scratchCard(const ScratchBlock& block)
{
    ScratchCard card{&block, static_cast<int>(scan::splitViews(block.text).size()), block.text.size(), {}, {}, {}};
    const auto structure = foldStructure(block.name, block.text);
    std::vector<const FoldScope*> scopes;
    for (const auto& scope : structure.scopes)
        if (scope.kind != "boilerplate") scopes.push_back(&scope);
    const auto names = [](const FoldScope& scope, const std::string& name) { return scope.name == name || scope.target == name; };
    for (const auto* scope : scopes) card.declared.push_back(scope->target);
    for (const auto& promised : block.promises)
        if (std::ranges::none_of(scopes, [&](const FoldScope* s) { return names(*s, promised); })) card.missing.push_back(promised);
    if (!block.promises.empty())
        for (const auto* scope : scopes)
            if (!scope->parent && std::ranges::none_of(block.promises, [&](const std::string& p) { return names(*scope, p); }))
                card.unpromised.push_back(scope->target);
    return card;
}

History ScratchSource::history(const std::string& to, const Scope& scope, std::size_t) const { return singleRevisionHistory(to, list(to, scope)); }

std::vector<FileText> ScratchSource::read(const std::vector<FileRef>& refs) const
{
    std::vector<FileText> out;
    out.reserve(refs.size());
    for (const auto& ref : refs) {
        const ScratchBlock* block = ref.path.starts_with(kScratchPrefix) ? findScratch(store_, std::string_view(ref.path).substr(kScratchPrefix.size())) : nullptr;
        if (ref.revision != revision_) out.push_back(FileText::unknown());
        else if (!block || block->state >= ScratchState::integrated) out.push_back(FileText::missing());
        else out.push_back(FileText::known(block->text));
    }
    return out;
}

Listing ScratchSource::list(const std::string& revision, const Scope& scope) const
{
    Listing out;
    if (revision != revision_) return out;
    out.known = true;
    for (const ScratchBlock* block : scratchBlocks(store_))
        if (const std::string path = std::string(kScratchPrefix) + block->name; block->state < ScratchState::integrated && inScope(scope, path)) {
            out.paths.push_back(path);
            out.notes.emplace(path, cardLine(scratchCard(*block)));
        }
    return out;
}

std::optional<std::string> ScratchSource::resolve(const std::string& name) const
{
    return name == revision_ ? std::optional<std::string>(revision_) : std::nullopt;
}

}  // namespace sub0canvas
