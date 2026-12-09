#pragma once
/// @file doc_layers.hpp
/// The layered document (docs/LAYERED_DOCUMENT.md): one document seen at several abstractions, every layer bound to the same STABLE block identities rather
/// than to line numbers. A block is a semantic part of a file (a function or method, as `foldRegions` finds them); its id is assigned when the block first
/// appears and carried through edits by reconciliation (signature, then name, then content similarity), so a layer item made against one revision still
/// names the right code after a SYMBOL replace, a whole-file rewrite or a rename. Lines are resolved only when a layer is rendered. Text outside every
/// block falls back to a path and line, valid for the revision it was found in.
///
/// Slice 1 builds the block index and the ISSUES layer (compiler errors and failing tests, parsed from a gate's verdict); slice 2 adds the first issues
/// inline (`layerInline`). The layer item, its summary and
/// its detail are layer-neutral, so the review and prose layers reuse them. Pure data, no I/O.

#include "sub0canvas/block_index.hpp"
#include "sub0canvas/layer.hpp"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace sub0canvas {

/// The issues in a verdict: every compiler diagnostic (`path:line:col: error: ...`, Python's `path:line: msg`) anchored exactly to the block holding the
/// line, and every failing test (`FAIL n - name: message`) anchored to its SUSPECT block: the block named like the test, else the block whose string and
/// character literals best match the tokens of the expression under test, rarer tokens weighing more. Diagnostics with the same message (line numbers
/// aside) are ONE issue with an anchor per place. `sources` (the test files, by path) lets a runner that names the test's line (`(eval_test.py:8)`)
/// but not its expression be localised from that line.
[[nodiscard]] std::vector<LayerItem> parseIssues(const std::string& verdict, const BlockIndex& index, const std::map<std::string, std::string>& sources = {});

class Store;    // store.hpp: only a pointer is held here, so this header does not include it
struct Query;

/// A turn's diff hunks, counted (`HunkMapping`): all of them, those outside every block, and those only in blocks that show none.
struct HunkCounts
{
    std::size_t total = 0;
    std::size_t outside = 0;
    std::size_t unshown = 0;
};

/// Everything a snapshot is made of, by field name, so that a new field never breaks a caller (docs/MOCK_SQUAD.md section 6, question 3). The defaults write
/// the minimum: texts by content id, every event from `eventsFrom`, and no `layerMeta` unless the caller gives one (`issuesLayerMeta()` for the issues layer).
struct SnapshotSpec
{
    int turn = 0;
    std::map<std::string, std::string> files;                       ///< the text of every file now
    std::map<std::string, int> revisions;                           ///< each path's revision number (`revision`)
    std::map<std::string, std::string> revisionIds;                 ///< each path's revision as an OPAQUE string (A1); a path without one gets "r<number>"
    std::map<std::string, std::vector<LayerItem>> layers;
    std::map<std::string, LayerMeta> layerMeta;                     ///< what each layer says about itself; a layer without an entry has none (the issues layer's is `issuesLayerMeta()`)
    std::map<std::string, std::string> policies;                    ///< the policies that made this snapshot, by role: {"loop":"mock-loop@1"} (A13)
    std::map<std::string, std::string> textIds;                     ///< a path's content id when the caller already has it (saves hashing a text that has not changed)
    std::size_t eventsFrom = 0;                                     ///< the position in `index.events()` this snapshot's events start at: what earlier snapshots carried
    const Store* store = nullptr;                                   ///< projects selected store items into layers, replacing any namesake in the flat layer input.
                                                                    ///< also carries the store snapshot with authorship, for existing consumers
    const Query* storeQuery = nullptr;                              ///< with `store`: what the snapshot selects (A11, a private item stays out by default); null: the default query
    std::map<std::string, std::vector<HunkSpan>> blockHunks;        ///< the changed lines of each block, by block id, written on that block's events of `turn` as `hunks`
    std::optional<HunkCounts> hunkCounts;                           ///< this turn's diff hunks, written as the turn's `diffHunks`; nullopt: not measured
    std::set<std::string>* textsCarried = nullptr;                  ///< the content ids earlier snapshots of this document carried, updated with this one's: a text is written once
                                                                    ///< per document (null: this snapshot carries every text it refers to, so it stands alone)
};

/// The library's own description of the issues layer (`parseIssues`), for `SnapshotSpec::layerMeta`.
[[nodiscard]] const LayerMeta& issuesLayerMeta();

/// The file name a revision's text is kept under, `<path>.r<revision>`, with `%` written `%25` and `/` written `%2F` so that the name is flat, reversible
/// (a viewer decodes it with `decodeURIComponent`) and cannot collide the way `/` to `_` did.
[[nodiscard]] std::string revisionFileName(const std::string& path, int revision);

/// The interchange form (schema `layered-doc-1`, docs/LAYERED_DOCUMENT.md, BACKBONE.md section 7): the files at their revisions, the index, its history and every
/// layer, one JSON object a viewer reads without the program (sub0canvas). Per file `revision`, `revisionId` and `textId`; a top-level `texts` holding each text
/// once per document (`textsCarried`); `eventsFrom` with only the events from there on; `policies`, `layerMeta`; per item `id` (its key); per anchor `column`,
/// `endLine` and `endColumn` where known.
[[nodiscard]] std::string layeredJson(const SnapshotSpec& spec, const BlockIndex& index);

/// A layer's summary, one line per item, each at most `lineChars`: "3 issues ...:\n 1. test modulo: ... - in term() (lines 40-52)". "" for no items.
[[nodiscard]] std::string layerSummary(const std::vector<LayerItem>& items, const BlockIndex& index, std::size_t lineChars = 170);
/// One item in full: the producer's text, then its anchor resolved now (the block's current numbered lines, or the line it was found at), or that its
/// block is gone (an orphan).
[[nodiscard]] std::string layerDetail(const LayerItem& item, const BlockIndex& index, const std::map<std::string, std::string>& files);
/// The first `count` items in full, as `layerDetail` renders them, for a verdict that shows the first few without a read (slice 2). A function already
/// shown for an earlier item is named, not repeated. Items are added while the text stays within `maxChars` (the first always); the rest are named as
/// readable with `=== READ: ISSUE n ===`. "" for no items or a `count` of 0.
[[nodiscard]] std::string layerInline(const std::vector<LayerItem>& items, const BlockIndex& index, const std::map<std::string, std::string>& files,
                                      std::size_t count = 3, std::size_t maxChars = 3000);
/// `path:line` for every item that resolves to a block, one per line: text a folded view reads as focus, so the anchored blocks stay open.
[[nodiscard]] std::string layerFocus(const std::vector<LayerItem>& items, const BlockIndex& index);

/// The item numbers a reply asks to read: `=== READ: ISSUE 3 ===` (also `ISSUES 3 5`), in order.
[[nodiscard]] std::vector<int> parseIssueReads(const std::string& reply);

}  // namespace sub0canvas
