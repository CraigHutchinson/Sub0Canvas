// What a file declares, and where it writes a name (R-BLK-13 and 14, docs/BLOCK_DISCOVERY.md 4.5 "Declared and used names"). Both are read from the
// syntax tree on each call and never stored.
#pragma once

#include "sub0canvas/blocks.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas {

/// A function or type a file declares, without its body.
struct Declaration
{
    std::string kind, name, qualifiedName, signature;
    std::string summary;   ///< the first line of its doc comment or docstring, "" when it has none
    int first = 0, last = 0, nameLine = 0;
};

/// The declarations of `text` in source order, those of embedded languages included.
[[nodiscard]] std::vector<Declaration> declarationsOf(std::string_view path, std::string_view text);

/// The places a file writes a name. It errs towards reporting and never says which definition is meant: every `x.run()` is a use of `run`.
struct NameUses
{
    std::vector<NameUse> sites;   ///< in file order
    std::string unread;           ///< why a use could be missing from `sites`, "" when the whole file was read
};

/// The uses of `name` in `text`, its declarations left out. `name` may be qualified (`Parser::term`): the last part is matched, and only a use written with
/// a scope (`::`) that contradicts the rest is dropped. A text that does not hold the name is not parsed, so a scope costs a parse per file that does.
/// Calls a tree cannot show (made by a macro, a string, reflection or a function pointer) are not found.
[[nodiscard]] NameUses usesOf(std::string_view path, std::string_view text, std::string_view name);

[[nodiscard]] std::string_view useKindName(NameUse::Kind kind);

}  // namespace sub0canvas
