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
    std::string requestId, requestDigest;   ///< the command that asked for it, so the same command asked again finds this answer; empty: none
};
[[nodiscard]] bool operator==(const CanvasEdit& a, const CanvasEdit& b);

[[nodiscard]] std::string canvasEditJson(const CanvasEdit& edit);
/// Reads a `canvas.edit@1` payload; the error names what is missing or not understood.
[[nodiscard]] std::expected<CanvasEdit, std::string> parseCanvasEdit(std::string_view json);

/// The record of one accepted change from `before` (nullopt: the file did not exist) to `after`. It keeps in `bodies` what a replay can need: the text
/// edited, and the new text when no line operations make it. The error is the body store's.
[[nodiscard]] std::expected<CanvasEdit, std::string> recordEdit(const std::string& path, const std::optional<std::string>& before, const std::string& after,
                                                               const std::string& by, BodyStore& bodies);

/// The recorded edits in merge order, as the reducer folds them; `StoreState::ext<CanvasEditsState>()`.
struct CanvasEditsState
{
    std::vector<CanvasEdit> edits;
};

/// Adds the reducer of `canvas.edit@1`; false when the kind already had one.
[[nodiscard]] bool registerCanvasReducers(ReducerRegistry& registry);

/// Applies `recorded` to `canvas`, in order. Call it before the current texts are loaded, then `replaceText` whatever they changed since: an edit whose
/// base is not the canvas's current text (a change made outside the canvas) first takes the canvas to that base, as `external`. The error names the first
/// edit that cannot be applied: a body not held, or operations that do not make the recorded result.
[[nodiscard]] std::expected<void, std::string> replayEdits(Canvas& canvas, const CanvasEditsState& recorded, const BodyStore& bodies);

}  // namespace sub0canvas
