// The command line's shared error, argument and output helpers (cli_util.hpp).
#include "cli_util.hpp"

#include "git_source.hpp"

#include <charconv>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <random>
#include <system_error>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace sub0canvas::app {

void fail(std::string message, int code)
{
    throw CliError{code, std::move(message)};
}

std::optional<Args::Arg> Args::next()
{
    while (next_ < argc_) {
        std::string a = argv_[next_++];
        if (!operandsOnly_ && a == "--") { operandsOnly_ = true; continue; }
        const bool operand = operandsOnly_ || a.empty() || a[0] != '-';
        return Arg{std::move(a), operand};
    }
    return std::nullopt;
}

std::expected<std::string, CliError> Args::value(const std::string& option)
{
    if (next_ >= argc_) return std::unexpected(CliError{kUsageError, option + " needs a value"});
    return std::string{argv_[next_++]};
}

std::expected<std::size_t, CliError> parseCount(const std::string& option, const std::string& value)
{
    std::size_t count = 0;
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), count);
    if (error != std::errc{} || end != value.data() + value.size())
        return std::unexpected(CliError{kUsageError, "invalid value for " + option});
    return count;
}

std::expected<void, CliError> requireValue(const std::string& what, const std::string& value)
{
    if (!value.empty() && value.find_first_of("\r\n") == std::string::npos) return {};
    return std::unexpected(CliError{kUsageError, std::format("{} needs a value on one line", what)});
}

std::expected<void, CliError> requireRevision(const std::string& what, const std::string& value)
{
    if (revisionName(value)) return {};
    return std::unexpected(CliError{kUsageError, std::format("{} is not a revision: {}", what, value)});
}

bool setBinaryStdout()
{
#ifdef _WIN32
    return _setmode(_fileno(stdout), _O_BINARY) != -1;
#else
    return true;
#endif
}

std::int64_t nowEpochSeconds()
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string randomHex(std::size_t bytes)
{
    static constexpr char kHex[] = "0123456789abcdef";
    std::random_device device;
    std::string out;
    out.reserve(bytes * 2);
    for (std::size_t i = 0; i < bytes; ++i) {
        const unsigned v = device() & 0xffu;
        out += kHex[v >> 4];
        out += kHex[v & 0x0fu];
    }
    return out;
}

std::optional<std::string> readBoundedStdin(std::size_t maxBytes)
{
    std::string text(maxBytes + 1, '\0');
    std::cin.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<std::size_t>(std::cin.gcount()));
    if (text.size() > maxBytes) return std::nullopt;
    return text;
}

}  // namespace sub0canvas::app
