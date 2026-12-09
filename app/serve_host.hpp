#pragma once
// What `sub0canvas serve` answers (docs/QUERY.md section 10): one process, one request line in, one response out, routed by the request's `schema`.
// `session-1` holds the sessions and their views and takes the commands that change something; `query-1` reads through a view; `review-1` reads and adds to
// the review of a view's repository; `canvas-event-provider-1` reads an event source;
// `saved-view-1` reads and publishes the saved-view catalog. No transport here: a loop or a test feeds `handle`.

#include "browse_query.hpp"
#include "catalog_host.hpp"
#include "document_editor.hpp"
#include "review_host.hpp"
#include "event_provider.hpp"

#include "sub0canvas/presence.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <istream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas::io {

inline constexpr std::string_view kSessionSchema = "session-1";

struct ServeOptions
{
    std::map<std::string, std::string, std::less<>> repos{};   ///< the name a client asks for, to its directory: the only repositories it can reach
    std::filesystem::path archive{};                         ///< the `archive` event source; empty: none
    LiveEventsOptions live{};                                ///< the `live` event source; no root: none
    std::size_t maxSessions = 16;                            ///< past it the session used least recently is closed
    std::size_t maxViews = 8;                                ///< over all sessions; past it the view used least recently is closed
    std::size_t maxRequestBytes = 2 * 1024 * 1024;
    std::string actor{};      ///< who the transport vouches for (`person/<name>`, `agent/<name>`); empty: nothing may be changed and no review is served
    std::string document{};   ///< the log's name in each repository; empty: the repository's default
    std::function<Instant()> clock{};         ///< seconds since 1970; empty: the system's
    std::function<std::string()> nonce{};     ///< names confirmations; empty: 128 random bits
    CommandPolicy commands{};
    std::filesystem::path views{};   ///< the saved-view catalog's repository; empty: none
    /// A `saved-view-1` request names its `actor` and the caller vouches for it. Only for a caller that authenticates its own clients and forwards none of
    /// their bytes unchecked; never for a bridge that passes a browser's requests through.
    bool actorsVouched = false;
};

/// The next line of `input` without its newline, or false at its end. Of a line longer than `maxBytes` only `maxBytes + 1` are kept, which
/// `ServeHost::handle` refuses: a client cannot make the server hold what it will not read.
[[nodiscard]] bool readRequestLine(std::istream& input, std::string& line, std::size_t maxBytes);

/// `handle` may be called from several threads when no two calls at once are of the same lane (`laneOf`); a fold has none. Every failure is
/// a structured error in the schema of the request; a client that finds its session or view gone (`not-found` naming `session` or `view`) opens another.
class ServeHost
{
public:
    explicit ServeHost(ServeOptions options);

    [[nodiscard]] std::string handle(std::string_view request);
    /// What `request` must not run beside: empty for a fold of the documents it carries, which touches nothing of the server's; `view <id>` for what reads
    /// through one view (a `query-1` question, a fold of its repository); `host` for everything else, which changes what the server or a repository holds.
    [[nodiscard]] std::string laneOf(std::string_view request) const;
    [[nodiscard]] std::size_t maxRequestBytes() const { return options_.maxRequestBytes; }

private:
    struct View
    {
        std::string id, session, repo;   ///< `repo`: its directory
        bool worktree = false;
        std::shared_ptr<BrowseQuery> query;   ///< shared with a question being answered while the view is closed or crowded out
    };
    struct Request;

    [[nodiscard]] std::string sessionRequest(Request& request, std::string_view line);
    /// `prepare` and `edit`, and the `commands` list.
    [[nodiscard]] std::string commandRequest(Request& request, std::string_view line);
    [[nodiscard]] std::string reviewRequest(const Request& request, std::string_view line);
    [[nodiscard]] std::string catalog(Request& request, std::string_view line);
    /// `presence` and `peers`.
    [[nodiscard]] std::string presenceRequest(const Request& request);
    [[nodiscard]] Instant now() const;
    /// The editor of `view`'s repository, kept so that it reads only what is new of the log. For the host's lane alone.
    [[nodiscard]] app::DocumentEditor& editor(const View& view);
    /// The event source a request names, opened at its first use. Throws the protocol's refusal.
    [[nodiscard]] EventProvider& events(const std::string& source);
    /// The session named by `request`, now the one used most recently. Throws the protocol's refusal.
    void useSession(const Request& request);
    /// The view named by `request` in its session, now the one used most recently. Throws the protocol's refusal.
    [[nodiscard]] View useView(const Request& request);
    void closeSession(const std::string& id);
    /// Removes the views `which` names and gives them to the caller, to end them after it unlocks `tables_`, which it holds.
    template <class Which>
    [[nodiscard]] std::list<View> takeViews(Which&& which);

    ServeOptions options_;
    CommandGate gate_;
    std::unique_ptr<EventProvider> archive_, live_;
    std::mutex tables_;                 ///< guards `sessions_` and `views_`, which every lane reads; the rest belongs to the `host` lane alone
    std::list<std::string> sessions_;   ///< most recently used first
    std::list<View> views_;             ///< most recently used first
    std::map<std::string, PresenceTable> presence_;   ///< by repository directory
    std::map<std::string, app::ClaimReader> claims_;  ///< by repository directory
    std::map<std::string, app::DocumentEditor> editors_;   ///< by repository directory
    std::uint64_t nextSession_ = 1, nextView_ = 1;
};

}  // namespace sub0canvas::io
