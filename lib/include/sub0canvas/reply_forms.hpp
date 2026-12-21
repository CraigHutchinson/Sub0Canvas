#pragma once
/// @file reply_forms.hpp
/// The reply forms a model is taught, beside the parser that reads them: `parseCanvasReply` (canvas.hpp) and `applyEdits` (edits.hpp). A consumer puts these
/// blocks in its prompts as they are, so a change of syntax is made once; `test_replies` feeds every form, with its placeholders filled in, back through the parser.
/// Placeholders are in angle brackets. No form ends in a line break: the text around it supplies one.

#include <string_view>

namespace sub0canvas::reply_forms {

/// Replace a few lines that occur once in a file.
inline constexpr std::string_view kSearchReplace =
    "=== EDIT: <path> ===\n"
    "<<<<<<< SEARCH\n"
    "<a few lines copied exactly from the file, without the line numbers>\n"
    "=======\n"
    "<what replaces them>\n"
    ">>>>>>> REPLACE\n"
    "=== END EDIT ===";

/// Replace, or add, one whole function by name.
inline constexpr std::string_view kSymbol =
    "=== EDIT: <path> SYMBOL <function name> ===\n"
    "<the whole function, from its signature to its last line>\n"
    "=== END EDIT ===";

/// A whole file.
inline constexpr std::string_view kFile =
    "=== FILE: <path> ===\n"
    "<file content>\n"
    "=== END FILE ===";

/// A whole file whose text holds control lines: closed by a token of the writer's choosing.
inline constexpr std::string_view kFileUntil =
    "=== FILE: <path> UNTIL token ===\n"
    "<file content>\n"
    "=== END FILE token ===";

}  // namespace sub0canvas::reply_forms
