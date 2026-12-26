#pragma once
// What the commands of `sub0canvas` share: one error channel, one walk over the arguments and one way to write bytes. Nothing here ends the process: a failure
// travels to `main`, which prints it and returns its code, so a test can run a command's parsing in process.
#include <cstddef>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <utility>

namespace sub0canvas::app {

/// One line to stderr.
template <class... A> void eprintln(std::format_string<A...> f, A&&... a)
{
    std::println(stderr, f, std::forward<A>(a)...);
}

inline constexpr int kUsageError = 2;       ///< the command could not be understood, and every error of `snapshot` and `history`
inline constexpr int kOperationalError = 1; ///< a command that was understood and could not be done

/// Why a command stopped: what `main` returns, and what it prints after "sub0canvas: ".
struct CliError
{
    int code = kUsageError;
    std::string message;
};

/// Throws the CliError that `main` reports.
[[noreturn]] void fail(std::string message, int code = kUsageError);

/// The value, or the error thrown.
template <class T> T orFail(std::expected<T, CliError> result)
{
    if (!result) throw std::move(result.error());
    if constexpr (!std::is_void_v<T>) return std::move(*result);
}

/// The arguments after the command's name, in order.
class Args
{
public:
    struct Arg
    {
        std::string text;
        bool operand = false;   ///< not an option: empty, without a leading '-', or after "--"
    };

    Args(int argc, const char* const* argv, int first) : argv_(argv), argc_(argc), next_(first) {}

    /// The next argument, or nullopt at the end. "--" is consumed: everything after it is an operand.
    [[nodiscard]] std::optional<Arg> next();
    /// The argument that follows `option`, whatever it looks like; a usage error when there is none.
    [[nodiscard]] std::expected<std::string, CliError> value(const std::string& option);

private:
    const char* const* argv_;
    int argc_;
    int next_;
    bool operandsOnly_ = false;
};

/// The count `option` was given, read whole: empty, signed, trailing junk ("8abc") and overflow are a usage error, never a partial read or a wrap.
[[nodiscard]] std::expected<std::size_t, CliError> parseCount(const std::string& option, const std::string& value);

/// A usage error when `value` is empty or holds a line break: git is asked about names one per line.
[[nodiscard]] std::expected<void, CliError> requireValue(const std::string& what, const std::string& value);

/// A usage error when git could not take `value` as a revision (`revisionName`, git_source.hpp).
[[nodiscard]] std::expected<void, CliError> requireRevision(const std::string& what, const std::string& value);

/// Makes stdout carry bytes unchanged (no CRLF translation on Windows); false when the mode cannot be set.
[[nodiscard]] bool setBinaryStdout();

/// A `std::filesystem::path` decoded from UTF-8 bytes.
[[nodiscard]] inline std::filesystem::path utf8Path(std::string_view text)
{
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

/// `path` formatted with forward slashes as UTF-8 bytes.
[[nodiscard]] inline std::string portablePath(const std::filesystem::path& path)
{
    const auto text = path.generic_u8string();
    return std::string(text.begin(), text.end());
}

}  // namespace sub0canvas::app
