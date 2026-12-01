#pragma once
// The `fabric-ref-1` store: an event log in git refs, one stream a writer, one commit a batch (Sub0Fabric docs/CONTRACTS.md sections 3, 5 and 6; Sub0Canvas
// docs/AGENT_REVIEW.md section 5). Built here against Fabric's contract and moved there when a second consumer needs it, so it knows nothing of Sub0Canvas
// beyond the event and its line codec. Crash atomicity (L11): `whole` - a batch is one commit and the ref moves by compare-and-swap. It never fetches or pushes.
#include "sub0canvas/event.hpp"

#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sub0canvas::app {

/// One namespace or writer id as one path or ref component (contract section 5): bytes in `[a-z0-9-]` stand, every other byte is `_` and two lower-case hex
/// digits, the empty id is `_`, and a name Windows reserves has its first byte escaped.
[[nodiscard]] std::string encodeRefName(std::string_view id);

/// A record read from a stream: the event and its 1-based position in its writer's stream.
struct StreamRecord
{
    Event event;
    std::uint64_t position = 0;
};

/// `cursor-1`'s content: per writer, the records consumed.
using StreamCursor = std::map<WriterId, std::uint64_t>;

/// Where each stream of a store ends: ref name to commit id. The contents at given tips never change, so tips are a cut of one store.
using RefTips = std::map<std::string, std::string>;

class GitRefLog
{
public:
    /// The store under `prefix` (`refs/<something>/<document>`) of the repository at `repo`. `meta` is the JSON object each commit's `segment.json` carries
    /// for the domain (empty: none).
    GitRefLog(std::string repo, std::string prefix, std::string meta = {}) : repo_(std::move(repo)), prefix_(std::move(prefix)), meta_(std::move(meta)) {}

    /// One batch on `writer`'s stream: one commit, or nothing. A refusal (another writer's event, a line that cannot be framed, a ref that moved since it was
    /// read) writes none of the batch, then or later; read again and stamp again before retrying (L7). An empty batch changes nothing (L1).
    [[nodiscard]] std::expected<void, std::string> append(const WriterId& writer, std::span<const Event> batch);

    /// The store's tips now.
    [[nodiscard]] std::expected<RefTips, std::string> tips() const;
    /// Every record up to `tips` that `cursor` has not consumed, merged by `(lamport, writer)`. A cursor ahead of the store is an error (L8); so is damage.
    [[nodiscard]] std::expected<std::vector<StreamRecord>, std::string> readAt(const RefTips& tips, const StreamCursor& cursor = {}) const;
    [[nodiscard]] std::expected<std::vector<StreamRecord>, std::string> read(const StreamCursor& cursor = {}) const;

    [[nodiscard]] const std::string& prefix() const { return prefix_; }
    [[nodiscard]] std::string refOf(const WriterId& writer) const;
    /// A seam for the test that moves the ref between `append`'s read of the tip and its compare-and-swap.
    void beforeSwap(std::function<void()> hook) { beforeSwap_ = std::move(hook); }

private:
    std::string repo_, prefix_, meta_;
    std::function<void()> beforeSwap_;
};

}  // namespace sub0canvas::app
