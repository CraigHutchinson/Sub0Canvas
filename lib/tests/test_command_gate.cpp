// The command gate (command_gate.hpp): confirmation before steering or spending, one doing per request name across a restart, and the rate limit.
#include "sub0canvas/command_gate.hpp"
#include "sub0platform/testing/check.hpp"

#include <cstdint>
#include <string>

using namespace sub0canvas;

namespace {

const CommandSpec kRun{"fixture.run", "toy-1", "run", CommandClass::spend, "Run it?", {"what"}};
const CommandSpec kSay{"fixture.say", "toy-1", "say", CommandClass::answer, "", {}};

CommandAsked asked(std::string requestId, std::string digest = "d1", std::string session = "s1")
{
    return {std::move(session), "person/a", "doc", std::move(requestId), std::move(digest)};
}

template <class T>
std::string codeOf(const std::expected<T, CommandRefusal>& result) { return result ? std::string("ok") : result.error().code; }

constexpr const char* kFirst = "request-00000001";
constexpr const char* kSecond = "request-00000002";

}  // namespace

int main()
{
    StoreOptions options;
    CHECK(registerCommandReducers(options.registry));
    int names = 0;
    const auto nonce = [&] { return "c" + std::to_string(++names); };
    CommandGate gate({.confirmationTtl = 100, .perWindow = 3, .window = 60}, nonce);
    CommandReceiptsState none;

    // a command that spends is not done without a confirmation of exactly this request
    CHECK_EQ(codeOf(gate.admit(kRun, asked(kFirst), "", none, 0)), std::string("confirmation-required"));
    CHECK_EQ(codeOf(gate.admit(kRun, asked(kFirst), "c0", none, 0)), std::string("confirmation-stale"));
    const auto confirmed = gate.prepare(kRun, asked(kFirst), none, 0);
    CHECK(confirmed.has_value());
    CHECK_EQ(confirmed->expires, Instant{100});
    CHECK_EQ(codeOf(gate.admit(kRun, asked(kFirst, "d2"), confirmed->name, none, 1)), std::string("confirmation-stale"));
    CHECK_EQ(codeOf(gate.admit(kRun, asked(kFirst, "d1", "s2"), confirmed->name, none, 1)), std::string("confirmation-stale"));
    CommandAsked elsewhere = asked(kFirst);
    elsewhere.scope = "other";
    CHECK_EQ(codeOf(gate.admit(kRun, elsewhere, confirmed->name, none, 1)), std::string("confirmation-stale"));
    CHECK_EQ(codeOf(gate.admit(kRun, asked(kFirst), confirmed->name, none, 100)), std::string("confirmation-stale"));   // expired
    CHECK_EQ(codeOf(gate.admit(kRun, asked(kFirst), confirmed->name, none, 99)), std::string("ok"));
    CHECK_EQ(codeOf(gate.admit(kRun, asked(kFirst), confirmed->name, none, 99)), std::string("confirmation-stale"));    // admits once
    CHECK_EQ(codeOf(gate.prepare(kSay, asked(kSecond), none, 0)), std::string("bad-request"));
    CHECK_EQ(codeOf(gate.prepare(kRun, asked("short"), none, 0)), std::string("bad-request"));

    // the receipt goes to the log; a new process, folding it, answers the same request with the first result and does nothing
    Store store(std::move(options));
    const CommandReceipt receipt{"person/a", kFirst, "d1", kRun.id, R"({"job":7})"};
    const auto parsed = parseCommandReceipt(commandReceiptJson(receipt));
    CHECK(parsed.has_value());
    if (!parsed) return finish();
    CHECK_EQ(parsed->result, receipt.result);
    const auto event = [](std::uint64_t lamport, std::string payload) {
        return Event{std::string(kCommandReceiptKind), {"clone", "person/a"}, lamport, "fixture.run", "", std::move(payload), ""};
    };
    store.merge({event(1, commandReceiptJson(receipt)), event(2, commandReceiptJson({"person/a", kFirst, "d9", kRun.id, "{}"})), event(3, "{}")});
    const CommandReceiptsState* folded = store.state().extIf<CommandReceiptsState>();
    CHECK(folded != nullptr);
    if (!folded) return finish();
    const CommandReceiptsState& done = *folded;
    CHECK_EQ(done.receipts.size(), std::size_t{1});   // the first of a name stands; a record missing members is skipped
    CommandGate restarted({.perWindow = 3}, nonce);
    const auto again = restarted.admit(kRun, asked(kFirst), "", done, 500);
    CHECK(again.has_value() && again->replayed == std::optional<std::string>(R"({"job":7})"));
    CHECK_EQ(codeOf(restarted.admit(kRun, asked(kFirst, "d2"), "", done, 500)), std::string("request-id-reused"));
    CHECK_EQ(codeOf(restarted.admit(kSay, asked(kFirst), "", done, 500)), std::string("request-id-reused"));
    CHECK_EQ(codeOf(restarted.prepare(kRun, asked(kFirst, "d2"), done, 500)), std::string("request-id-reused"));

    // the rate limit counts what is admitted, within the window
    CommandGate busy({.perWindow = 2, .window = 60}, nonce);
    CHECK_EQ(codeOf(busy.admit(kSay, asked(kFirst), "", none, 0)), std::string("ok"));
    CHECK_EQ(codeOf(busy.admit(kSay, asked(kSecond), "", none, 30)), std::string("ok"));
    CHECK_EQ(codeOf(busy.admit(kSay, asked("request-00000003"), "", none, 59)), std::string("rate-limited"));
    CHECK_EQ(codeOf(busy.admit(kSay, asked("request-00000003"), "", none, 60)), std::string("ok"));

    // confirmations waiting are bounded: the oldest goes
    CommandGate small({.maxPending = 1}, nonce);
    const auto older = small.prepare(kRun, asked(kFirst), none, 0), newer = small.prepare(kRun, asked(kSecond), none, 0);
    CHECK(older.has_value() && newer.has_value());
    CHECK_EQ(codeOf(small.admit(kRun, asked(kFirst), older->name, none, 1)), std::string("confirmation-stale"));
    CHECK_EQ(codeOf(small.admit(kRun, asked(kSecond), newer->name, none, 1)), std::string("ok"));

    // Pretty-printed command receipt JSON must strip trailing whitespace/newline from result.
    const auto parsedReceipt = parseCommandReceipt("{\n  \"actor\":\"person/a\",\n  \"requestId\":\"r1\",\n  \"digest\":\"d1\",\n  \"command\":\"c1\",\n  \"result\": {\"ok\":true}\n}\n");
    CHECK(parsedReceipt.has_value() && parsedReceipt->result == R"({"ok":true})");

    return finish();
}
