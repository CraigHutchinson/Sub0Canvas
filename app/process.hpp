#pragma once
// One child process, started from an argument vector: no shell reads the arguments, so a name holding `$`, a quote or `;` is only a name.
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sub0canvas::app {

/// Environment variables for a child, name and value.
using EnvironmentValues = std::vector<std::pair<std::string, std::string>>;

struct ProcessSpec
{
    std::vector<std::string> arguments;   ///< UTF-8; the first names the program, found on `PATH` (an `.exe` on Windows)
    std::string_view input;               ///< the child's standard input; empty gives it an empty one, never this process's
    EnvironmentValues set;                ///< added to this process's environment for the child, over what it holds
    std::vector<std::string> unset;       ///< taken from the child's environment
};

/// What the child wrote to standard output (its standard error is this process's), or nullopt when it could not be started, did not exit with 0, or an
/// argument or variable holds a NUL, which a process cannot be given.
/// On Windows, other code in this process that starts a child inheriting every handle while this runs would hold the pipes open, and the answer would wait
/// for that child too.
[[nodiscard]] std::optional<std::string> runProcess(const ProcessSpec& spec);

}  // namespace sub0canvas::app
