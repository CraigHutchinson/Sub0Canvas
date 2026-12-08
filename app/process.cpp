#include "process.hpp"

#include <algorithm>
#include <cstddef>
#include <functional>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <thread>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#endif

namespace sub0canvas::app {
namespace {

constexpr std::size_t kChunk = 65536;

/// Whether a later entry of `set` gives the same variable again: the last value given is the one the child gets.
template<class Same>
bool givenAgain(const EnvironmentValues& set, std::size_t at, Same same)
{
    return std::any_of(set.begin() + static_cast<std::ptrdiff_t>(at) + 1, set.end(), [&](const auto& later) { return same(later.first, set[at].first); });
}

bool holdsNul(const std::string& s) { return s.find('\0') != std::string::npos; }

bool giveable(const ProcessSpec& spec)
{
    return !spec.arguments.empty() && std::ranges::none_of(spec.arguments, holdsNul)
        && std::ranges::none_of(spec.set, [](const auto& v) { return holdsNul(v.first) || holdsNul(v.second); });
}

#ifdef _WIN32

struct Handle
{
    HANDLE at = nullptr;
    Handle() = default;
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { reset(); }
    void reset()
    {
        if (at && at != INVALID_HANDLE_VALUE) CloseHandle(at);
        at = nullptr;
    }
};

std::wstring wide(std::string_view s)
{
    if (s.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), size);
    return out;
}

/// One argument as the C runtime reads it back from a command line: in quotes, with the backslashes before a quote doubled.
void appendQuoted(std::wstring& line, const std::wstring& argument)
{
    if (!line.empty()) line += L' ';
    line += L'"';
    std::size_t backslashes = 0;
    for (const wchar_t c : argument) {
        if (c == L'\\') { ++backslashes; continue; }
        line.append(c == L'"' ? 2 * backslashes + 1 : backslashes, L'\\');
        backslashes = 0;
        line += c;
    }
    line.append(2 * backslashes, L'\\');
    line += L'"';
}

bool sameName(std::wstring_view a, std::wstring_view b)
{
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

/// This process's environment with the child's changes, as `CreateProcessW` takes it.
std::wstring environmentOf(const ProcessSpec& spec)
{
    std::vector<std::wstring> changed;
    for (const auto& name : spec.unset) changed.push_back(wide(name));
    for (const auto& [name, value] : spec.set) changed.push_back(wide(name));
    std::wstring block;
    if (wchar_t* held = GetEnvironmentStringsW()) {
        for (const wchar_t* entry = held; *entry; entry += std::wstring_view(entry).size() + 1) {
            const std::wstring_view line(entry);
            const std::wstring_view name = line.substr(0, line.find(L'=', 1));   // from 1: a drive's directory is a variable named `=C:`
            if (std::ranges::none_of(changed, [&](const std::wstring& c) { return sameName(c, name); })) block.append(line).push_back(L'\0');
        }
        FreeEnvironmentStringsW(held);
    }
    for (std::size_t i = 0; i < spec.set.size(); ++i) {
        if (givenAgain(spec.set, i, [](const std::string& a, const std::string& b) { return sameName(wide(a), wide(b)); })) continue;
        block.append(wide(spec.set[i].first)).append(L"=").append(wide(spec.set[i].second)).push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}

/// The program on `PATH` alone: `CreateProcessW` would look in the current directory first. An entry may be written in quotes, which are not its name.
std::wstring programPath(const std::wstring& name)
{
    std::wstring path(GetEnvironmentVariableW(L"PATH", nullptr, 0), L'\0');
    if (path.empty()) return {};
    path.resize(GetEnvironmentVariableW(L"PATH", path.data(), static_cast<DWORD>(path.size())));
    std::wstring found(32768, L'\0');
    for (std::size_t from = 0; from < path.size();) {
        const std::size_t to = std::min(path.find(L';', from), path.size());
        std::wstring folder = path.substr(from, to - from);
        std::erase(folder, L'"');
        from = to + 1;
        if (folder.empty()) continue;
        const DWORD size = SearchPathW(folder.c_str(), name.c_str(), L".exe", static_cast<DWORD>(found.size()), found.data(), nullptr);
        if (size > 0 && size < found.size()) return found.substr(0, size);
    }
    return {};
}

/// A pipe whose `childs` end alone a child may inherit.
bool pipeFor(Handle& ours, Handle& childs, bool childReads)
{
    Handle& read = childReads ? childs : ours;
    Handle& write = childReads ? ours : childs;
    return CreatePipe(&read.at, &write.at, nullptr, 1u << 16) && SetHandleInformation(childs.at, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
}

std::optional<std::string> run(const ProcessSpec& spec)
{
    const std::wstring program = programPath(wide(spec.arguments.front()));
    if (program.empty()) return std::nullopt;
    std::wstring line;
    for (const auto& argument : spec.arguments) appendQuoted(line, wide(argument));

    SECURITY_ATTRIBUTES inherited{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    Handle in, out, error, toChild, fromChild;
    if (spec.input.empty()) in.at = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherited, OPEN_EXISTING, 0, nullptr);
    else if (!pipeFor(toChild, in, true)) return std::nullopt;
    if (!pipeFor(fromChild, out, false)) return std::nullopt;
    const HANDLE ourError = GetStdHandle(STD_ERROR_HANDLE);
    if (!ourError || ourError == INVALID_HANDLE_VALUE || !DuplicateHandle(GetCurrentProcess(), ourError, GetCurrentProcess(), &error.at, 0, TRUE, DUPLICATE_SAME_ACCESS))
        error.at = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherited, OPEN_EXISTING, 0, nullptr);

    // Only these three: another thread's pipes must not stay open in this child, or their readers never see an end.
    HANDLE handles[] = {in.at, out.at, error.at};
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<std::byte> attributes(size);
    auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
    if (!InitializeProcThreadAttributeList(list, 1, 0, &size)) return std::nullopt;
    const bool listed = UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof handles, nullptr, nullptr);

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof startup;
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = in.at;
    startup.StartupInfo.hStdOutput = out.at;
    startup.StartupInfo.hStdError = error.at;
    startup.lpAttributeList = list;
    std::wstring environment = environmentOf(spec);
    PROCESS_INFORMATION child{};
    const DWORD flags = CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT | (GetConsoleWindow() ? 0u : CREATE_NO_WINDOW);
    const bool started = listed && CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, TRUE, flags, environment.data(), nullptr, &startup.StartupInfo, &child);
    DeleteProcThreadAttributeList(list);
    if (!started) return std::nullopt;
    Handle process, thread;
    process.at = child.hProcess;
    thread.at = child.hThread;
    in.reset();
    out.reset();

    std::string answer;
    {
        std::jthread writer;
        // Left early (no memory for the answer), the child is ended before the writer is joined: both could otherwise wait on a full pipe.
        struct End
        {
            Handle& output;
            HANDLE child;
            bool read = false;
            ~End()
            {
                if (read) return;
                output.reset();
                TerminateProcess(child, 1);
            }
        };
        if (!spec.input.empty())
            writer = std::jthread([&] {
                for (std::string_view left = spec.input; !left.empty();) {
                    DWORD wrote = 0;
                    if (!WriteFile(toChild.at, left.data(), static_cast<DWORD>(std::min(left.size(), kChunk)), &wrote, nullptr)) break;   // it stopped reading
                    left.remove_prefix(wrote);
                }
                toChild.reset();
            });
        End end{fromChild, process.at};
        char buffer[kChunk];
        for (DWORD got = 0; ReadFile(fromChild.at, buffer, sizeof buffer, &got, nullptr) && got > 0;) answer.append(buffer, got);
        end.read = true;
        fromChild.reset();
    }
    DWORD code = 1;
    if (WaitForSingleObject(process.at, INFINITE) != WAIT_OBJECT_0 || !GetExitCodeProcess(process.at, &code) || code != 0) return std::nullopt;
    return answer;
}

#else

struct Descriptor
{
    int at = -1;
    Descriptor() = default;
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    ~Descriptor() { reset(); }
    void reset()
    {
        if (at >= 0) ::close(at);
        at = -1;
    }
};

#ifndef __linux__
/// Closed in every child this process starts, but for the copy a child is given. Where a descriptor can be made so, it is: a child started by another thread
/// between the two calls would otherwise hold it.
bool keepFromChildren(int descriptor) { return ::fcntl(descriptor, F_SETFD, FD_CLOEXEC) == 0; }
#endif

bool outputPipe(Descriptor& ours, Descriptor& childs)
{
    int ends[2];
#ifdef __linux__
    if (::pipe2(ends, O_CLOEXEC) != 0) return false;
#else
    if (::pipe(ends) != 0 || !keepFromChildren(ends[0]) || !keepFromChildren(ends[1])) return false;
#endif
    ours.at = ends[0];
    childs.at = ends[1];
    return true;
}

/// A socket, not a pipe: writing to a child that has stopped reading then fails instead of raising `SIGPIPE` in this process.
bool inputSocket(Descriptor& ours, Descriptor& childs)
{
    int ends[2];
#ifdef __linux__
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) != 0) return false;
#else
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, ends) != 0 || !keepFromChildren(ends[0]) || !keepFromChildren(ends[1])) return false;
#endif
    ours.at = ends[0];
    childs.at = ends[1];
#ifdef SO_NOSIGPIPE
    const int on = 1;
    ::setsockopt(ours.at, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
    return ::fcntl(ours.at, F_SETFL, O_NONBLOCK) == 0;
}

#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

/// Give the child its input and take its output until it closes it, neither waiting on the other.
bool exchange(Descriptor& toChild, Descriptor& fromChild, std::string_view input, std::string& answer)
{
    char buffer[kChunk];
    while (fromChild.at >= 0) {
        pollfd watched[2] = {{fromChild.at, POLLIN, 0}, {toChild.at, POLLOUT, 0}};   // a closed one is -1, which poll skips
        if (::poll(watched, 2, -1) < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (watched[1].revents != 0) {
            const auto wrote = ::send(toChild.at, input.data(), input.size(), kSendFlags);
            if (wrote >= 0) input.remove_prefix(static_cast<std::size_t>(wrote));
            if (input.empty() || (wrote < 0 && errno != EINTR && errno != EAGAIN)) toChild.reset();
        }
        if (watched[0].revents != 0) {
            const auto got = ::read(fromChild.at, buffer, sizeof buffer);
            if (got > 0) answer.append(buffer, static_cast<std::size_t>(got));
            else if (got == 0) fromChild.reset();
            else if (errno != EINTR) return false;
        }
    }
    return true;
}

std::vector<std::string> environmentOf(const ProcessSpec& spec)
{
    const auto changed = [&](std::string_view name) {
        return std::ranges::find(spec.unset, name) != spec.unset.end() || std::ranges::any_of(spec.set, [&](const auto& v) { return v.first == name; });
    };
    std::vector<std::string> out;
    for (char** entry = environ; entry && *entry; ++entry) {
        const std::string_view line(*entry);
        if (!changed(line.substr(0, line.find('=')))) out.emplace_back(line);
    }
    for (std::size_t i = 0; i < spec.set.size(); ++i)
        if (!givenAgain(spec.set, i, std::equal_to<std::string>{})) out.push_back(spec.set[i].first + "=" + spec.set[i].second);
    return out;
}

std::vector<char*> pointers(std::vector<std::string>& strings)
{
    std::vector<char*> out;
    out.reserve(strings.size() + 1);
    for (auto& s : strings) out.push_back(s.data());
    out.push_back(nullptr);
    return out;
}

std::optional<std::string> run(const ProcessSpec& spec)
{
    Descriptor toChild, childIn, fromChild, childOut;
    if (!spec.input.empty() && !inputSocket(toChild, childIn)) return std::nullopt;
    if (!outputPipe(fromChild, childOut)) return std::nullopt;

    auto arguments = spec.arguments;
    auto environment = environmentOf(spec);
    const auto argv = pointers(arguments);
    const auto envp = pointers(environment);

    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attributes;
    if (::posix_spawn_file_actions_init(&actions) != 0) return std::nullopt;
    if (::posix_spawnattr_init(&attributes) != 0) {
        ::posix_spawn_file_actions_destroy(&actions);
        return std::nullopt;
    }
    bool ready = (spec.input.empty() ? ::posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0)
                                     : ::posix_spawn_file_actions_adddup2(&actions, childIn.at, 0)) == 0;
    ready = ready && ::posix_spawn_file_actions_adddup2(&actions, childOut.at, 1) == 0;
    sigset_t defaults;
    ::sigemptyset(&defaults);
    ::sigaddset(&defaults, SIGPIPE);   // a host that ignores it would have its children ignore it too
    sigset_t blocked;
    ::sigemptyset(&blocked);   // nor does a thread's blocked set pass to the child
    ready = ready && ::posix_spawnattr_setsigdefault(&attributes, &defaults) == 0 && ::posix_spawnattr_setsigmask(&attributes, &blocked) == 0
         && ::posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK) == 0;
    pid_t child = -1;
    const bool started = ready && ::posix_spawnp(&child, argv.front(), &actions, &attributes, argv.data(), envp.data()) == 0;
    ::posix_spawnattr_destroy(&attributes);
    ::posix_spawn_file_actions_destroy(&actions);
    if (!started) return std::nullopt;
    childIn.reset();
    childOut.reset();

    // Waited for however this is left, an exception for want of memory included.
    struct Reaped
    {
        pid_t child;
        Descriptor &input, &output;
        int status = 0;
        pid_t waited = 0;
        void wait()
        {
            input.reset();
            output.reset();   // before waiting: a child still writing must see its reader gone
            do waited = ::waitpid(child, &status, 0);
            while (waited < 0 && errno == EINTR);
        }
        ~Reaped() { if (waited == 0) wait(); }
    } reaped{child, toChild, fromChild};

    std::string answer;
    const bool exchanged = exchange(toChild, fromChild, spec.input, answer);
    reaped.wait();
    const int status = reaped.status;
    if (!exchanged || reaped.waited != child || !WIFEXITED(status) || WEXITSTATUS(status) != 0) return std::nullopt;
    return answer;
}

#endif

}  // namespace

std::optional<std::string> runProcess(const ProcessSpec& spec)
{
    if (!giveable(spec)) return std::nullopt;
    return run(spec);
}

}  // namespace sub0canvas::app
