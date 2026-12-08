#pragma once
// A pin of one cut of an event source (docs/QUERY.md, "Pins"): the base64url, without padding, of
// {"v":1,"scope":..,"document":"source","sequence":..,"version":..,"frontier":{frontier-1}}.
#include "sub0canvas/frontier.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace sub0canvas::io {

struct EventPin
{
    std::string scope;      ///< the scope whose source is pinned
    std::string sequence;   ///< the source document's content id
    std::string version;    ///< what the cut showed: the source, its layers, its events and which of them were hidden
    Frontier frontier;      ///< the events of the cut
};

[[nodiscard]] std::string encodePin(const EventPin& pin);
/// Nothing for any text that `encodePin` does not write.
[[nodiscard]] std::optional<EventPin> decodePin(std::string_view text);

}  // namespace sub0canvas::io
