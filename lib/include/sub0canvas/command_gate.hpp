#pragma once
/// @file command_gate.hpp
/// What stands between a request to change something and its doing (docs/AUTHORING.md section 3): a command declares its class, a command that steers or
/// spends is confirmed first, the same command asked again answers what it answered the first time, and an actor's commands are rate limited. Receipts
/// are events (`command.receipt@1`), appended with the command's own, so a restart still does a command once. Pure: no I/O; the clock and the source of
/// confirmation names are passed in.

#include "sub0canvas/claims.hpp"   // Instant
#include "sub0canvas/store.hpp"

#include <cstddef>
#include <deque>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sub0canvas {

/// `answer` adds to a conversation; `steer` changes what the document or a worker does; `spend` uses money or a metered resource.
enum class CommandClass { answer, steer, spend };
[[nodiscard]] std::string_view commandClassName(CommandClass klass);

/// One command a host offers, as its manifest lists it.
struct CommandSpec
{
    std::string id;                  ///< `document.edit`
    std::string schema, op;          ///< the request that does it
    CommandClass klass = CommandClass::steer;
    std::string title;               ///< what a confirmation asks
    std::vector<std::string> show;   ///< the request members a confirmation shows
};

/// The record of one command done: who asked, by which name, what was asked (`envelope::requestDigest`) and the answer's members as a JSON object.
struct CommandReceipt
{
    std::string actor, requestId, digest, command, result;
};

inline constexpr std::string_view kCommandReceiptKind = "command.receipt@1";
[[nodiscard]] std::string commandReceiptJson(const CommandReceipt& receipt);
/// Reads a `command.receipt@1` payload; the error names what is missing.
[[nodiscard]] std::expected<CommandReceipt, std::string> parseCommandReceipt(std::string_view json);

/// The receipts by actor and request id, as the reducer folds them (`StoreState::ext<CommandReceiptsState>()`). The first of a name stands.
struct CommandReceiptsState
{
    std::map<std::pair<std::string, std::string>, CommandReceipt> receipts;
    [[nodiscard]] const CommandReceipt* find(const std::string& actor, const std::string& requestId) const;
};
/// Adds the reducer of `command.receipt@1`; false when the kind already had one.
[[nodiscard]] bool registerCommandReducers(ReducerRegistry& registry);

struct CommandPolicy
{
    Instant confirmationTtl = 120;       ///< seconds a confirmation stands
    std::size_t perWindow = 60;          ///< commands an actor may have done in one window
    Instant window = 60;
    std::size_t maxPending = 64;         ///< confirmations waiting; past it the oldest goes
};

/// One request to do a command. `scope` names what it would change (a document), so a confirmation for one is none for another.
struct CommandAsked
{
    std::string session, actor, scope, requestId, digest;
};

/// `code`: `bad-request`, `request-id-reused`, `confirmation-required`, `confirmation-stale`, `rate-limited`.
struct CommandRefusal
{
    std::string code, field, message;
};
struct Confirmation
{
    std::string name;      ///< what the command's request carries as `confirmation`
    Instant expires = 0;
};
struct Admission
{
    std::optional<std::string> replayed;   ///< set: done before; this was its result, and nothing is to be done
};

class CommandGate
{
public:
    /// `nonce` returns a name nobody can guess, different every time.
    CommandGate(CommandPolicy policy, std::function<std::string()> nonce);

    /// A confirmation for a `steer` or `spend` command, bound to this session, scope, request id, command and digest.
    [[nodiscard]] std::expected<Confirmation, CommandRefusal> prepare(const CommandSpec& command, const CommandAsked& asked,
                                                                      const CommandReceiptsState& done, Instant now);
    /// Whether to do it. A confirmation admits once. After doing it the host appends the receipt with the command's events.
    [[nodiscard]] std::expected<Admission, CommandRefusal> admit(const CommandSpec& command, const CommandAsked& asked, std::string_view confirmation,
                                                                 const CommandReceiptsState& done, Instant now);

private:
    struct Pending
    {
        std::string name, command;
        CommandAsked asked;
        Instant expires = 0;
    };
    CommandPolicy policy_;
    std::function<std::string()> nonce_;
    std::deque<Pending> pending_;   ///< oldest first
    std::map<std::string, std::deque<Instant>, std::less<>> recent_;   ///< by actor, the times of admitted commands within the window
};

}  // namespace sub0canvas
