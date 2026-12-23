// The shared request and response envelope (Sub0Fabric docs/CONTRACTS.md section 7, E1 to E6), through a protocol made up here: the module knows no operation.
// Expected texts are written by hand from the contract.
#include "sub0platform/testing/check.hpp"
#include "envelope.hpp"
#include "sub0canvas/content_id.hpp"

#include <cstdint>
#include <optional>
#include <string>

using namespace sub0canvas;

namespace {

struct Request : envelope::Common
{
    std::string name;
    std::optional<std::int64_t> limit;
};

Request parse(const std::string& text)
{
    Request r;
    envelope::parse(text, "toy-1", r, [&](const std::string& key, simdjson::ondemand::value v) {
        if (key == "name") r.name = envelope::stringValue(v, key);
        else if (key == "limit") r.limit = envelope::wholeValue(v, key);
        else return false;
        return true;
    });
    return r;
}

std::string codeOf(const std::string& text)
{
    try {
        (void)parse(text);
    } catch (const envelope::Failure& f) {
        return f.code + " " + f.field;
    } catch (const simdjson::simdjson_error&) {
        return "not-json";
    }
    return "ok";
}

}  // namespace

int main()
{
    {   // E1 and E5: op, an echoed id of either kind, a matching schema, and unknown names kept
        const Request r = parse(R"({"schema":"toy-1","op":"hello","id":7,"name":"a","other":[1]})");
        CHECK_EQ(r.op, std::string("hello"));
        CHECK_EQ(r.idJson, std::string("7"));
        CHECK_EQ(r.unknown.size(), std::size_t{1});
        CHECK_EQ(parse(R"({"op":"x","id":"abc"})").idJson, std::string("\"abc\""));
        CHECK_EQ(codeOf(R"({"schema":"toy-2","op":"x"})"), std::string("unsupported-schema schema"));
        CHECK_EQ(codeOf(R"({"op":"x","id":[1]})"), std::string("bad-request id"));
        CHECK_EQ(codeOf(R"({"op":5})"), std::string("bad-request op"));
        CHECK_EQ(codeOf(R"({"op":"x","limit":-1})"), std::string("bad-request limit"));
        CHECK_EQ(codeOf("[]"), std::string("not-json"));
    }
    {   // E2: both responses, byte for byte
        CHECK_EQ(envelope::errorResponse("toy-1", "hello", "7", {"not-found", "name", "no such name"}),
                 std::string(R"({"schema":"toy-1","ok":false,"op":"hello","id":7,"error":{"code":"not-found","field":"name","message":"no such name"}})"));
        const Request r = parse(R"({"op":"hello","extra":1})");
        json::Writer w;
        envelope::open(w, "toy-1", r);
        CHECK_EQ(envelope::pageLimit(w, std::optional<std::int64_t>{500}, 10, 100), std::size_t{100});   // E4: clamped, and said so
        envelope::next(w, std::nullopt);
        envelope::close(w, r, true);
        CHECK_EQ(w.take(), std::string(R"({"schema":"toy-1","ok":true,"op":"hello","limit":100,"clamped":true,"next":null,"unknownFields":["extra"]})"));
    }
    {   // E6: a token this server did not issue
        CHECK_EQ(envelope::tokenNumber("12"), std::size_t{12});
        bool refused = false;
        try { (void)envelope::tokenNumber("12x"); } catch (const envelope::Failure& f) { refused = f.code == "bad-cursor"; }
        CHECK(refused);
    }
    {   // idempotent commands: the digest is of what is asked, whatever the spelling and whatever names the asking
        constexpr std::string_view without[] = {"id", "requestId"};
        const auto digest = [&](std::string_view text) { return envelope::requestDigest(text, without); };
        const std::string one = digest(R"({"op":"edit","path":"a b","ops":[{"from":1,"text":"x\n"}],"id":1,"requestId":"aaaaaaaaaaaaaaaa"})");
        CHECK_EQ(one, contentId(R"({"op":"edit","ops":[{"from":1,"text":"x\n"}],"path":"a b"})"));
        CHECK_EQ(digest("{ \"requestId\":\"bbbbbbbbbbbbbbbb\", \"ops\" : [ { \"text\":\"x\\u000a\", \"from\": 1 } ], \"path\":\"a\\u0020b\", \"op\":\"edit\" }"), one);
        CHECK(digest(R"({"op":"edit","path":"a b","ops":[{"from":2,"text":"x\n"}]})") != one);
        CHECK(digest(R"({"op":"edit","in":{"id":1}})") != digest(R"({"op":"edit","in":{"id":2}})"));   // only the top level names the asking
        for (const std::string_view bad : {std::string_view(R"({"a":1,"a":2})"), std::string_view("[1]"), std::string_view(R"({"a":tru})")}) {
            bool refused = false;
            try { (void)digest(bad); } catch (const envelope::Failure& f) { refused = f.code == "bad-request"; }
            CHECK(refused);
        }
        CHECK(envelope::validRequestId("abcdefgh-IJKL_12"));
        CHECK(!envelope::validRequestId("abcdefgh-IJKL_1"));
        CHECK(!envelope::validRequestId("abcdefgh IJKL_12"));
        CHECK(!envelope::validRequestId(std::string(65, 'a')));
    }
    {   // a long unknown name is echoed cut between characters
        std::string name = "a";
        for (int i = 0; i < 40; ++i) name += "\xc3\xa9";
        const Request r = parse("{\"op\":\"hello\",\"" + name + "\":1}");
        json::Writer w;
        envelope::open(w, "toy-1", r);
        envelope::close(w, r, true);
        const std::string written = w.take();
        CHECK(simdjson::validate_utf8(written.data(), written.size()));
    }
    return finish();
}
