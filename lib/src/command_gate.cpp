#include "sub0canvas/command_gate.hpp"

#include "envelope.hpp"
#include "json_util.hpp"

#include <algorithm>

namespace sub0canvas {
namespace {

/// The earlier receipt of this name, or nullptr. Throws nothing: a name used for another command is the refusal.
std::expected<const CommandReceipt*, CommandRefusal> earlier(const CommandSpec& command, const CommandAsked& asked, const CommandReceiptsState& done)
{
    if (!envelope::validRequestId(asked.requestId))
        return std::unexpected(CommandRefusal{"bad-request", "requestId", "16 to 64 of A-Z, a-z, 0-9, _ and -"});
    const CommandReceipt* receipt = done.find(asked.actor, asked.requestId);
    if (receipt && (receipt->digest != asked.digest || receipt->command != command.id))
        return std::unexpected(CommandRefusal{"request-id-reused", "requestId", "this name was used for another request"});
    return receipt;
}

}  // namespace

std::string_view commandClassName(CommandClass klass)
{
    switch (klass) {
    case CommandClass::answer: return "answer";
    case CommandClass::steer: return "steer";
    case CommandClass::spend: return "spend";
    }
    return "spend";
}

std::string commandReceiptJson(const CommandReceipt& r)
{
    json::Writer w;
    w.beginObject().kv("actor", r.actor).kv("requestId", r.requestId).kv("digest", r.digest).kv("command", r.command);
    w.kvRaw("result", r.result.empty() ? "{}" : std::string_view(r.result)).endObject();
    return w.take();
}

std::expected<CommandReceipt, std::string> parseCommandReceipt(std::string_view text)
{
    CommandReceipt r;
    try {
        json::withObject(text, [&](simdjson::ondemand::object& obj) {
            for (auto f : obj) {
                const std::string_view k = json::keyOf(f);
                simdjson::ondemand::value v = f.value();
                if (k == "actor") r.actor = json::toString(v);
                else if (k == "requestId") r.requestId = json::toString(v);
                else if (k == "digest") r.digest = json::toString(v);
                else if (k == "command") r.command = json::toString(v);
                else if (k == "result") r.result = std::string(std::string_view(v.raw_json()));
            }
        });
    } catch (const simdjson::simdjson_error& e) {
        return std::unexpected(std::string{"command.receipt: "} + e.what());
    }
    if (r.actor.empty() || r.requestId.empty() || r.digest.empty() || r.command.empty())
        return std::unexpected(std::string{"command.receipt: actor, requestId, digest and command are required"});
    return r;
}

const CommandReceipt* CommandReceiptsState::find(const std::string& actor, const std::string& requestId) const
{
    const auto at = receipts.find({actor, requestId});
    return at == receipts.end() ? nullptr : &at->second;
}

bool registerCommandReducers(ReducerRegistry& registry)
{
    return registry.add(std::string{kCommandReceiptKind}, [](StoreState& s, const Event& e) {
        auto receipt = parseCommandReceipt(e.payload);
        if (!receipt) { ++s.skipped; return; }
        auto key = std::pair{receipt->actor, receipt->requestId};
        s.ext<CommandReceiptsState>().receipts.try_emplace(std::move(key), std::move(*receipt));
    });
}

CommandGate::CommandGate(CommandPolicy policy, std::function<std::string()> nonce) : policy_(policy), nonce_(std::move(nonce)) {}

std::expected<Confirmation, CommandRefusal> CommandGate::prepare(const CommandSpec& command, const CommandAsked& asked,
                                                                 const CommandReceiptsState& done, Instant now)
{
    if (const auto receipt = earlier(command, asked, done); !receipt) return std::unexpected(receipt.error());
    if (command.klass == CommandClass::answer)
        return std::unexpected(CommandRefusal{"bad-request", "command", "this command takes no confirmation"});
    std::erase_if(pending_, [&](const Pending& p) { return p.expires <= now; });
    while (!pending_.empty() && pending_.size() >= std::max<std::size_t>(1, policy_.maxPending)) pending_.pop_front();
    pending_.push_back({nonce_(), command.id, asked, now + policy_.confirmationTtl});
    return Confirmation{pending_.back().name, pending_.back().expires};
}

std::expected<Admission, CommandRefusal> CommandGate::admit(const CommandSpec& command, const CommandAsked& asked, std::string_view confirmation,
                                                            const CommandReceiptsState& done, Instant now)
{
    const auto receipt = earlier(command, asked, done);
    if (!receipt) return std::unexpected(receipt.error());
    if (*receipt) return Admission{(*receipt)->result};   // done already: asking again needs no confirmation and counts against no limit

    auto confirmed = pending_.end();
    if (command.klass != CommandClass::answer) {
        if (confirmation.empty())
            return std::unexpected(CommandRefusal{"confirmation-required", "confirmation", "prepare the command first"});
        confirmed = std::ranges::find(pending_, confirmation, &Pending::name);
        const auto stale = CommandRefusal{"confirmation-stale", "confirmation", "that confirmation is not for this request any more: prepare it again"};
        if (confirmed == pending_.end()) return std::unexpected(stale);
        const CommandAsked& was = confirmed->asked;
        if (confirmed->expires <= now || confirmed->command != command.id || was.session != asked.session || was.actor != asked.actor
            || was.scope != asked.scope || was.requestId != asked.requestId || was.digest != asked.digest)
            return std::unexpected(stale);
    }
    auto& times = recent_[asked.actor];
    while (!times.empty() && times.front() + policy_.window <= now) times.pop_front();
    if (times.size() >= policy_.perWindow) return std::unexpected(CommandRefusal{"rate-limited", "", "too many commands: wait and ask again"});
    times.push_back(now);
    if (confirmed != pending_.end()) pending_.erase(confirmed);
    return Admission{};
}

}  // namespace sub0canvas
