#pragma once
/// @file layer.hpp
/// Layer data (docs/LAYERED_DOCUMENT.md; the item's rules: docs/clean/layer-item/): an item of any layer and the places it belongs. A place names a block by id or a path and line; resolving it needs the
/// block index (block_index.hpp), holding it does not. Pure data, no I/O.

#include <string>
#include <vector>

namespace sub0canvas {

/// Where a layer item belongs: a block id when it lies in a block (resolved to lines at render time), else a path and line of the revision it was found in.
struct Anchor
{
    enum class Confidence { exact, suspect, none };
    std::string blockId;
    std::string path;
    int line = 0;
    Confidence confidence = Confidence::none;   ///< exact: the producer named a line in the block; suspect: inferred (a failing test's subject)
    int column = 0;                             ///< 1-based column of the place on `line` (a compiler names it); 0: not known. Keeps several sites on one line apart
    int endLine = 0, endColumn = 0;             ///< the end of a range (A3): the line it ends on and the column just PAST its last character (0: a point, not a range)
};

/// One item of one layer: an issue, a review note, a prose description. Layer-neutral: every layer renders through `layerSummary` and `layerDetail`.
/// An item relates to ONE OR MANY places (1-N): the same diagnostic at twenty call sites is one item with twenty anchors, so it is reported, read and
/// fixed once (a rename applies at every anchor).
struct LayerItem
{
    std::string layer;            ///< "issues", "review", "prose"
    int number = 0;               ///< 1-based within the layer as it stands now: what `=== READ: ISSUE n ===` names
    std::string kind;             ///< issues: "error", "warning", "test"
    std::string title;            ///< one line
    std::string detail;           ///< the producer's full text (of the first occurrence when there are several)
    std::vector<Anchor> anchors;  ///< where it belongs, the first the primary; empty: nowhere known
    std::string key;              ///< the same item across turns while its number changes: issues use the test's name, or a hash of the message with numbers removed
};

/// What a layer says about itself (`layerMeta`): a viewer shows the label and the description, and the producer names who wrote it.
struct LayerMeta
{
    std::string label, description, producer;
};

}  // namespace sub0canvas
