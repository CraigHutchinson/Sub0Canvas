// review-1 (docs/AGENT_REVIEW.md, R-AUTH-1 to R-AUTH-5 as far as the command handler goes): a whole round between a person and an agent over one log.
// Expected values are written by hand from the design: what each actor sees, which events a command may make, and the shape of each refusal.
#include "sub0platform/testing/check.hpp"
#include "sub0canvas/anchor.hpp"
#include "sub0canvas/review_commands.hpp"

#include <string>
#include <vector>

using namespace sub0canvas;

namespace {

/// One actor's view of a shared log, as one command-line run makes it: replay everything, handle, append what was made.
struct Peer
{
    MemoryLog& log;
    std::string actor;

    std::string operator()(const std::string& request) const
    {
        MemoryLog batch;
        StoreOptions o;
        o.writer = {"clone", actor};
        o.sink = &batch;
        o.clock = [] { return std::string{"2026-01-01T00:00:00Z"}; };
        (void)registerSubscriptionReducers(o.registry);
        Store store(std::move(o));
        store.replay(log);
        ReviewCommands commands(store, actor);
        std::string out = commands.handle(request);
        for (const Event& e : batch.events()) log.append(e);
        return out;
    }
};

bool has(const std::string& response, const std::string& part) { return response.find(part) != std::string::npos; }

/// The text of the string member `name` (the first one), for a key the response made.
std::string textOf(const std::string& response, const std::string& name)
{
    const std::string mark = "\"" + name + "\":\"";
    const std::size_t at = response.find(mark);
    if (at == std::string::npos) return {};
    const std::size_t from = at + mark.size();
    return response.substr(from, response.find('"', from) - from);
}

/// The frontier object of an inbox answer.
std::string frontierOf(const std::string& response)
{
    const std::size_t at = response.find("\"frontier\":{");
    if (at == std::string::npos) return {};
    const std::size_t from = at + 11;
    return response.substr(from, response.find("]}", from) + 2 - from);
}

}  // namespace

int main()
{
    MemoryLog log;
    const Peer owner{log, "person/owner"}, agent{log, "agent/worker"};

    CHECK(has(owner(R"({"op":"subscribe","sub":"owner"})"), R"("ok":true)"));
    const std::string anchor = sourceAnchorJson(makeLineAnchor("src/calc.cpp", "abc", "int add(int a, int b) {\n    return a - b;\n}\n", 2));
    const std::string first = owner(R"({"op":"comment","title":"add subtracts","body":"add returns a - b","anchor":)" + anchor + "}");
    CHECK(has(first, R"("outcome":"created")"));
    const std::string key = textOf(first, "key");
    CHECK_EQ(key.size(), std::size_t{15});   // rv- and 12 hex digits
    const std::string second = owner(R"({"op":"comment","body":"Please name the overflow case."})");
    CHECK(textOf(second, "key") != key);
    // A second comment leaves the first open (it is one item put, not a layer reconciled).
    const std::string listed = agent(R"({"op":"list"})");
    CHECK(has(listed, R"("counts":{"items":2})"));
    CHECK(!has(listed, R"("state":"done")"));
    CHECK(has(listed, R"("at":"src/calc.cpp:2")"));
    CHECK(has(listed, R"("quote":"    return a - b;")"));

    CHECK(has(agent(R"({"op":"subscribe","sub":"worker"})"), R"("changed":true)"));
    const std::size_t afterSubscribe = log.events().size();
    CHECK(has(agent(R"({"op":"subscribe","sub":"worker"})"), R"("changed":false)"));
    CHECK_EQ(log.events().size(), afterSubscribe);

    // One page of two carries no frontier: acknowledging it would hide the second.
    const std::string page = agent(R"({"op":"inbox","sub":"worker","limit":1})");
    CHECK(has(page, R"("counts":{"items":2,)"));
    CHECK(!has(page, "\"frontier\""));
    const std::string token = textOf(page, "next");
    CHECK(!token.empty());
    CHECK(has(agent(R"({"op":"inbox","sub":"worker","limit":1,"cursor":")" + token + "\"}"), "\"frontier\""));

    const std::string inbox = agent(R"({"op":"inbox","sub":"worker"})");
    CHECK(has(inbox, R"("next":null)"));
    CHECK(has(inbox, "add subtracts"));
    CHECK_EQ(log.events().size(), afterSubscribe);   // reading adds nothing

    const std::string replied = agent(R"({"op":"reply","to":")" + key + R"(","body":"Fixed: it adds now.","key":"my-reply"})");
    CHECK(has(replied, R"("outcome":"created")"));
    const std::size_t afterReply = log.events().size();
    CHECK(has(agent(R"({"op":"reply","to":")" + key + R"(","body":"Fixed: it adds now.","key":"my-reply"})"), R"("outcome":"unchanged")"));
    CHECK_EQ(log.events().size(), afterReply);   // a retry with the same key makes no event
    CHECK(has(agent(R"({"op":"state","key":")" + key + R"(","state":"done","reason":"changed - to +"})"), R"("changed":true)"));
    CHECK(has(agent(R"({"op":"acknowledge","sub":"worker","frontier":)" + frontierOf(inbox) + "}"), R"("moved":true)"));

    // Its own reply and state change are not news to the agent.
    const std::string quiet = agent(R"({"op":"inbox","sub":"worker"})");
    CHECK(has(quiet, R"("counts":{"items":0,"events":0,)"));

    // They are news to the owner, with the thread and the reason.
    const std::string back = owner(R"({"op":"inbox","sub":"owner"})");
    CHECK(has(back, "Fixed: it adds now."));
    CHECK(has(back, R"("stateReason":"changed - to +","stateBy":"agent/worker")"));
    CHECK(has(back, R"("repliesTo":")" + key + "\""));

    // The same requests on a replayed log answer identically.
    CHECK_EQ(agent(R"({"op":"list"})"), agent(R"({"op":"list"})"));

    // Equal text from two writers is two comments.
    const std::string a = owner(R"({"op":"comment","body":"same words"})"), b = agent(R"({"op":"comment","body":"same words"})");
    CHECK(textOf(a, "key") != textOf(b, "key"));

    // Every refusal is structured and adds nothing.
    const std::size_t before = log.events().size();
    const std::vector<std::pair<std::string, std::string>> refused{
        {"not json", R"("code":"bad-request")"},
        {R"({"op":"fly"})", R"("code":"unknown-op")"},
        {R"({"schema":"query-1","op":"list"})", R"("code":"unsupported-schema")"},
        {R"({"op":"comment","message":"x"})", R"("code":"unknown-field","field":"message")"},
        {R"({"op":"state","key":"my-reply","state":"done","body":"x"})", R"("code":"unknown-field","field":"body")"},
        {R"({"op":"comment"})", R"("code":"bad-request","field":"body")"},
        {R"({"op":"reply","to":"nothing","body":"x"})", R"("code":"not-found","field":"to")"},
        {R"({"op":"state","key":")" + key + R"(","state":"done"})", R"("code":"bad-request","field":"reason")"},
        {R"({"op":"state","key":")" + key + R"(","state":"closed","reason":"x"})", R"("code":"bad-request","field":"state")"},
        {R"({"op":"comment","body":"x","key":")" + key + "\"}", R"("code":"bad-request","field":"key")"},
        {R"({"op":"inbox","sub":"owner"})", R"("code":"forbidden")"},
        {R"({"op":"inbox","sub":"nobody"})", R"("code":"not-found")"},
        {R"({"op":"acknowledge","sub":"worker","frontier":{"format":"frontier-1","writers":[{"namespace":"clone","writer":"person/owner","lamport":999}]}})",
         R"("code":"bad-request","field":"frontier")"},
        {R"({"op":"inbox","sub":"worker","cursor":"1.1"})", R"("code":"gone")"},
    };
    for (const auto& [request, expected] : refused) {
        const std::string response = agent(request);
        CHECK(has(response, R"("schema":"review-1","ok":false)"));
        CHECK(has(response, expected));
    }
    CHECK_EQ(log.events().size(), before);
    CHECK(reviewMayWrite(R"({"op":"reply"})"));
    CHECK(!reviewMayWrite(R"({"op":"inbox"})"));
    CHECK(!reviewMayWrite("junk"));
    // Only the member named `hiddenTagPrefixes` replaces the default: a value of that name does not stop private items being hidden.
    const std::string byValue = agent(R"({"op":"subscribe","sub":"tags","query":{"tags":["hiddenTagPrefixes"]}})");
    CHECK(has(byValue, R"("hiddenTagPrefixes":[")"));
    CHECK(has(agent(R"({"op":"subscribe","sub":"tags","query":{"hiddenTagPrefixes":[]}})"), R"("changed":true)"));
    CHECK(has(agent(R"({"op":"unsubscribe","sub":"tags"})"), R"("existed":true)"));
    {   // E2: an error thrown after reading op and id still echoes them.
        const std::string reply = agent(R"({"op":"list","id":"rv-e2","limit":0})");
        CHECK(reply.contains(R"("ok":false)") && reply.contains(R"("op":"list")") && reply.contains(R"("id":"rv-e2")"));
    }

    return finish();
}
