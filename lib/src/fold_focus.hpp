#pragma once
// How far each file is from what the reader is working on (docs/FOLDING.md 4.5): the order a floor raises files in and, reversed, the order folders close in.
#include "sub0canvas/outline.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas::detail {

/// The files of `listing` that the text of `path` includes or imports: C `#include`, Python `import` and `from`, JavaScript `import`, `export from` and
/// `require`. A name is taken relative to the file's folder, else as the end of a listed path; of several matches the nearest in the tree. Sorted.
[[nodiscard]] std::vector<std::string> referencedFiles(std::string_view path, std::string_view text, const std::vector<std::string>& listing);

/// `files` nearest first: those `spec.requests` name (the focus), then `spec.nearest` in its order, then what the focused files include or import, then the
/// files of their folders, then by steps through the tree. Files no nearer than each other keep their order. A request for a folder focuses every file in it.
/// `source` is read for the focused files only.
[[nodiscard]] std::vector<FileRef> byFocus(const FoldSpec& spec, std::vector<FileRef> files, const DocumentSource& source);

/// The steps between a folder and the nearest of the focused paths' folders (up to the shared one, then down); 0 with no focus.
[[nodiscard]] std::size_t folderDistance(const FoldSpec& spec, std::string_view folder);

}  // namespace sub0canvas::detail
