#pragma once
// The one writer and reader of event lines for the logs of app/ (the file log and the git-ref log): one `eventJson` object a line, each ended by '\n'
// (the canvas-event-1 shape; Sub0Fabric docs/CONTRACTS.md section 2). Pure; it lives here because both its users do.
#include "sub0canvas/event.hpp"

#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas::app {

/// `e` as one line with its newline. The error: a payload or an unknown member holding a newline, which would break the line framing.
[[nodiscard]] std::expected<std::string, std::string> eventLine(const Event& e);

/// Whole lines to events. A final line without '\n', and a line that is not an event, are errors naming the line, counted from `firstLine` (a caller with a
/// header or a torn-tail rule passes the lines after the one and before the other).
[[nodiscard]] std::expected<std::vector<Event>, std::string> parseEventLines(std::string_view text, std::size_t firstLine = 1);

}  // namespace sub0canvas::app
