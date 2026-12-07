#pragma once
// The versioned JSON request and response envelope every protocol over a log shares (Sub0Fabric docs/CONTRACTS.md section 7, clauses E1 to E6; query-1 and
// review-1 use it, and Fabric's protocol wave lifts it). It knows no operation, no document and no store: a protocol hands it its schema name, reads its own
// members and writes its own `at`. Internal (it names simdjson, which stays out of public headers).
#include "json_util.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas::envelope {

/// A request that cannot be answered: the error's code (E3 reserves `bad-request`, `unsupported-schema`, `unknown-op`, `unknown-field`, `not-found`,
/// `bad-cursor`, `not-available`, `gone`, `too-large`; a protocol may add its own), the member at fault (may be empty) and what is wrong. Thrown.
struct Failure
{
    std::string code, field, message;
};

/// The members the envelope owns (E1), and the names of those the protocol did not know (E5: what to do with them is the protocol's policy).
struct Common
{
    std::string op;
    std::string idJson;   ///< the request's `id` as JSON text, echoed; empty: none
    std::vector<std::string> unknown;
};

// Typed reads of one member; each throws `bad-request` naming `field`.
[[nodiscard]] std::string stringValue(simdjson::ondemand::value v, const std::string& field);
[[nodiscard]] std::int64_t wholeValue(simdjson::ondemand::value v, const std::string& field);   ///< zero or more
[[nodiscard]] bool boolValue(simdjson::ondemand::value v, const std::string& field);
[[nodiscard]] std::vector<std::string> stringList(simdjson::ondemand::value v, const std::string& field, std::size_t most);

/// Reads one request object into `out`: `schema` (checked against `schema`), `op` and `id` here, every other member through `member`, which returns false for
/// a name it does not know. Throws Failure, or simdjson_error when the text is not a JSON object.
void parse(std::string_view text, std::string_view schema, Common& out,
           const std::function<bool(const std::string& name, simdjson::ondemand::value value)>& member);

/// The whole response to a failed request (E2): never an exception, never an empty reply. `op` and `idJson` are written when the request got that far.
[[nodiscard]] std::string errorResponse(std::string_view schema, const std::string& op, const std::string& idJson, const Failure& failure);
/// Opens a successful response: `{"schema":..,"ok":true,"op":..,"id":..`. The protocol writes `at` and its payload, then calls `close`.
void open(json::Writer& w, std::string_view schema, const Common& request);
/// Writes `unknownFields` when `echo` (E5) and closes the response.
void close(json::Writer& w, const Common& request, bool echo);

/// A request's `limit` against the policy's default and maximum (E4): writes `limit`, and `clamped` when it was; throws for a limit below 1.
[[nodiscard]] std::size_t pageLimit(json::Writer& w, std::optional<std::int64_t> limit, std::size_t defaultItems, std::size_t maxItems);
/// Writes `next`: the page token, or null on the last page.
void next(json::Writer& w, const std::optional<std::string>& token);
/// A page token that is a number this server issued; throws `bad-cursor` otherwise (E6).
[[nodiscard]] std::size_t tokenNumber(std::string_view token);
/// The name a client gives a command so that asking again does it once: 16 to 64 of `[A-Za-z0-9_-]`.
[[nodiscard]] bool validRequestId(std::string_view id);
/// What a command asks, as one id: the content id of the request's canonical form (members sorted by name at every depth, no space, strings escaped one
/// way, numbers as written) without the top-level members in `without`, those that name the asking and not the command. Throws `bad-request` for text
/// that is not a JSON object, a member given twice or nesting past 32.
[[nodiscard]] std::string requestDigest(std::string_view request, std::span<const std::string_view> without);
/// A page offset is valid only for the cut that issued it. The cut is opaque to the envelope.
[[nodiscard]] std::size_t pageOffset(std::string_view token, std::string_view cut);
[[nodiscard]] std::string pageToken(std::size_t offset, std::string_view cut);

}  // namespace sub0canvas::envelope
