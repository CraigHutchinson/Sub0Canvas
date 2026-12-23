#pragma once
/// @file virtual_blocks.hpp
/// Blocks that no source file holds (docs/FOLDING.md 4.6 and 16; R-FOLD-14, 30 to 33). A volatile region is a named range of an existing file, kept in the
/// store and anchored to its first and last lines, so work can be handed out inside a file that has no marker regions. A scratch block is a named virtual file
/// whose text the store holds, with a record of who made it, what it is to contain and why. Neither is ever a block in the identity index. Everything is an
/// event; the reducers are added by `registerVirtualBlockReducers`, so replay gives the same blocks. Pure: no I/O, no clock reads.
#include "sub0canvas/claims.hpp"
#include "sub0canvas/outline.hpp"
#include "sub0canvas/source.hpp"
#include "sub0canvas/source_anchor.hpp"
#include "sub0canvas/store.hpp"

#include <cstdint>
#include <expected>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas {

/// Adds the reducers of the volatile region and scratch block events; false when one of the kinds already had one.
[[nodiscard]] bool registerVirtualBlockReducers(ReducerRegistry& registry);

// ---- volatile regions --------------------------------------------------------------------------------------------------------------------------------------

/// Names lines `first` to `last` of `path`, holding `text`, as the region `name` (letters, digits, `.`, `_`, `-`). It is claimed as `path#name`
/// (`TargetKind::region`) and goes with the store. Refused: a bad name or range, or a range that cuts across another region of the file without holding it.
[[nodiscard]] std::expected<void, std::string> putRegion(Store& store, const std::string& path, std::string_view text, const std::string& name, int first,
                                                         int last);
[[nodiscard]] std::expected<void, std::string> dropRegion(Store& store, const std::string& path, const std::string& name);
/// Where the volatile regions of `path` are in `text`, by their anchors; one whose first or last line can no longer be found is left out. Pass them to a fold
/// as `FoldSpec::regions`.
[[nodiscard]] std::vector<FoldRegionSpan> regionsIn(const Store& store, const std::string& path, std::string_view text);

// ---- scratch blocks ----------------------------------------------------------------------------------------------------------------------------------------

enum class ScratchState { open, ready, integrated, discarded };
[[nodiscard]] std::string_view toString(ScratchState state);

/// A scratch block as the fold holds it. `by` and `at` come from the event that made it, never from the creator's text.
struct ScratchBlock
{
    std::string name;       ///< its path under `kScratchPrefix`, extension and all: the name says the language
    std::string what, why;  ///< what it is to contain and the request it serves: required
    std::string where;      ///< a suggested destination, a hint only
    std::vector<std::string> promises;   ///< names it should declare
    std::string base;       ///< the revision it was made against
    WriterId by;
    std::uint64_t at = 0;   ///< the event's order
    std::string text;
    ScratchState state = ScratchState::open;
    std::string wentTo;     ///< where an integrated block's content went
};

inline constexpr std::string_view kScratchPrefix = "@scratch/";

struct ScratchRequest
{
    std::string name, what, why, where{};
    std::vector<std::string> promises{};
    std::string base{};
};
/// Refused without a name not yet taken, what it is to contain and why.
[[nodiscard]] std::expected<void, std::string> createScratch(Store& store, const ScratchRequest& request);
/// Replaces the text of an open or ready block. Refused while another writer than the store's holds a write claim on it, or on a part of it, at `now`.
[[nodiscard]] std::expected<void, std::string> writeScratch(Store& store, const std::string& name, const std::string& text, Instant now);
/// Open to ready and back, or to its end: integrated (saying where) or discarded. An ended block is not changed again. Refused under another writer's claim, as a
/// write is.
[[nodiscard]] std::expected<void, std::string> setScratchState(Store& store, const std::string& name, ScratchState state, Instant now,
                                                               const std::string& wentTo = {});
[[nodiscard]] const ScratchBlock* findScratch(const Store& store, std::string_view name);
/// Every block, ended ones included, by name.
[[nodiscard]] std::vector<const ScratchBlock*> scratchBlocks(const Store& store);

/// What an integrator sees without opening a block: its record, its size, and what it declares now against what it promised.
struct ScratchCard
{
    const ScratchBlock* block = nullptr;
    int lines = 0;
    std::size_t bytes = 0;
    std::vector<std::string> declared;     ///< the addresses of what its outline holds
    std::vector<std::string> missing;      ///< promised and not declared
    std::vector<std::string> unpromised;   ///< declared at the top and not promised, when anything was promised
};
[[nodiscard]] ScratchCard scratchCard(const ScratchBlock& block);

/// The open and ready blocks as files `@scratch/<name>` of one revision: mounted beside a project (`CompositeSource`), they fold, open and are claimed as
/// files are, and are in no source file, build or export. Borrows the store, which must outlive it.
class ScratchSource final : public DocumentSource
{
public:
    explicit ScratchSource(const Store& store, std::string revision = kWorktreeRevision) : store_(store), revision_(std::move(revision)) {}
    [[nodiscard]] History history(const std::string& to, const Scope& scope, std::size_t limit) const override;
    [[nodiscard]] std::optional<std::vector<PathChange>> changes(const std::string&, const std::string&) const override { return std::nullopt; }
    [[nodiscard]] std::vector<FileText> read(const std::vector<FileRef>& refs) const override;
    [[nodiscard]] Listing list(const std::string& revision, const Scope& scope) const override;
    [[nodiscard]] std::optional<std::string> resolve(const std::string& name) const override;

private:
    const Store& store_;
    std::string revision_;
};

}  // namespace sub0canvas
