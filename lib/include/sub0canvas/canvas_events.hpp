#pragma once
/// @file canvas_events.hpp
/// A canvas as events (`canvas.edit@1`): each accepted edit names the text it changed and the text it made by content id, so a process rebuilds the
/// canvas, its history and with it every pin from the log and a `BodyStore`. Pure: no I/O.

#include "sub0canvas/body_store.hpp"
#include "sub0canvas/canvas.hpp"
#include "sub0canvas/store.hpp"

#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas {

inline constexpr std::string_view kCanvasEditKind = "canvas.edit@1";

/// One accepted edit of one file.
struct CanvasEdit
{
    std::string path, by;
    std::string base;                  ///< the content id of the text edited; empty: the edit made the file
    std::string result;                ///< the content id of the text it left
    std::vector<CanvasOp> ops;         ///< in `base`'s line numbers; empty: the whole text is the body `result`
};
[[nodiscard]] bool operator==(const CanvasEdit& a, const CanvasEdit& b);

[[nodiscard]] std::string canvasEditJson(const CanvasEdit& edit);
/// Reads a `canvas.edit@1` payload; the error names what is missing or not understood.
[[nodiscard]] std::expected<CanvasEdit, std::string> parseCanvasEdit(std::string_view json);

/// The record of one accepted change from `before` (nullopt: the file did not exist) to `after`. It keeps in `bodies` what a replay can need: the text
/// edited, and the new text when no line operations make it. The error is the body store's.
[[nodiscard]] std::expected<CanvasEdit, std::string> recordEdit(const std::string& path, const std::optional<std::string>& before, const std::string& after,
                                                               const std::string& by, BodyStore& bodies);

/// Takes `canvas` to `text`, a change made outside it, adding the file if it is new. The change is made as line operations where they make these bytes,
/// so an edit made against an earlier text can still be carried over it; else the whole text is replaced.
void adoptText(Canvas& canvas, const std::string& path, const std::string& text, const std::string& by);

/// One change a client asks for, in the terms of the text it read.
struct TextChange
{
    enum class Kind { replaceLines, replaceText };
    Kind kind = Kind::replaceLines;
    int from = 0, to = 0;      ///< replaceLines: inclusive, 1-based; `to == from - 1` inserts before line `from`
    std::string quote;         ///< replaceText: the text replaced, which must occur exactly once
    std::string with;          ///< the new text; for replaceLines whole lines (a final newline is not needed; empty deletes them)
};

/// `code`: `bad-request`, `stale-base`, `not-found`, `ambiguous-address`, `conflict`.
struct EditRefusal
{
    std::string code, field, message;
};

struct EditPlan
{
    std::string before, after;   ///< the file's text now, and what it would be
    bool rebased = false;        ///< the changes were made against an older text and carried over what changed since
};

/// What `changes` would make of `path`, without doing it (a carried change is tried on `canvas`, which is left as it was). `base` is the content id of the text the client read: the current one, or an earlier one on this
/// canvas, over whose later edits the changes are carried when they do not overlap. All the changes of one request are of one kind: lines are numbered in
/// the base text, quotes are found in it one after another. Line endings stay as the file has them, and so does a missing final newline.
[[nodiscard]] std::expected<EditPlan, EditRefusal> planEdit(Canvas& canvas, const std::string& path, std::string_view base,
                                                            const std::vector<TextChange>& changes, const std::string& by);

/// The recorded edits in merge order, as the reducer folds them; `StoreState::ext<CanvasEditsState>()`.
struct CanvasEditsState
{
    std::vector<CanvasEdit> edits;
};

/// Adds the reducer of `canvas.edit@1`; false when the kind already had one.
[[nodiscard]] bool registerCanvasReducers(ReducerRegistry& registry);

/// Applies `recorded` to `canvas`, in order. Call it before the current texts are loaded, then `adoptText` whatever they changed since: an edit whose
/// base is not the canvas's current text (a change made outside the canvas) first takes the canvas to that base, as `external`. The error names the first
/// edit that cannot be applied: a body not held, or operations that do not make the recorded result.
[[nodiscard]] std::expected<void, std::string> replayEdits(Canvas& canvas, const CanvasEditsState& recorded, const BodyStore& bodies);

}  // namespace sub0canvas
