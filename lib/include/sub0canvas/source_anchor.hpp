#pragma once
/// Durable source addresses and their JSON interchange. See anchor.hpp for address construction.

#include <expected>
#include <string>
#include <string_view>

namespace sub0canvas {

/// A place in source as a producer observed it. Every field but `path` and `revision` is optional; the more is given, the more certain a resolution can be.
struct SourceAnchor
{
    std::string path;               ///< the file at `revision`
    std::string revision;           ///< opaque id of the revision `path`, the lines and the quote belong to (R-SRC-5)
    std::string quote;              ///< the anchored text, byte for byte (may span lines; empty: the whole block is anchored)
    std::string prefix, suffix;     ///< the text just before and after the quote (the context pair): tells equal quotes apart
    int line = 0, column = 0;       ///< where the quote starts at `revision` (1-based; 0: not known). A hint, never an authority
    int endLine = 0, endColumn = 0; ///< where it ends: the line, and the column just PAST its last character (0: not a range)
    std::string blockId;            ///< the block that held it at `revision`, in the identity space of the document it is resolved in; empty: derive it from `line`
    std::string textId;             ///< optional content id of the whole file text at `revision`: when the target text has the same id nothing changed and the
                                    ///< anchor resolves by position alone (duplicates included)
    bool operator==(const SourceAnchor&) const = default;   // every field: `HeldAnchor` (view.hpp) compares its anchor
};

/// A source anchor qualified by the identity space in which it was made.
struct DocumentAnchor
{
    std::string document;
    SourceAnchor source;
    bool operator==(const DocumentAnchor&) const = default;
};

/// An anchor as the JSON object the log carries (every member, in a fixed order), and back: unknown members are ignored; an anchor must name a path. The error
/// names the first problem.
[[nodiscard]] std::string sourceAnchorJson(const SourceAnchor& anchor);
[[nodiscard]] std::expected<SourceAnchor, std::string> parseSourceAnchor(std::string_view json);

}  // namespace sub0canvas
