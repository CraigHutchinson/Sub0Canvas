#pragma once

#include "browse_session.hpp"
#include "sub0canvas/query.hpp"

#include <list>
#include <string>
#include <string_view>
#include <unordered_map>

namespace sub0canvas::io {

/// `query-1` over a pinned Git revision (docs/QUERY.md section 10): `info`, `tree`, `file` and `blocks`. One request line in, one response out; every failure
/// is a structured error. Call it from one thread at a time.
class BrowseQuery
{
public:
    /// `backend` is what `info` reports.
    BrowseQuery(BrowseSession session, std::string backend, QueryPolicy policy = {});

    [[nodiscard]] std::string handle(std::string_view request);
    /// A root fold of the repository this view reads (`foldTreeToolJson`); of a working tree, as it is now.
    [[nodiscard]] std::expected<std::string, std::string> fold(std::string_view request);
    /// The `info` answer to no request: what a transport sends when the session opens.
    [[nodiscard]] std::string hello() { return handle(R"({"op":"info"})"); }

private:
    struct Request;
    [[nodiscard]] std::string answer(const Request& request);
    /// The file at `path`, from the few kept or read now. Throws the protocol's refusal.
    [[nodiscard]] const BrowseFile& load(const std::string& path, std::string& textId);
    [[nodiscard]] app::GitEntry find(std::string_view path);

    BrowseSession session_;
    std::string backend_;
    QueryPolicy policy_;
    std::unordered_map<std::string, std::string> issued_;   ///< content id to a path it was listed at: the only ids a `file` request may name
    std::list<std::pair<std::string, BrowseFile>> kept_;    ///< by path, most recent first
};

}  // namespace sub0canvas::io
