#pragma once
// `canvas-event-provider-1` (docs/QUERY.md): one event source, a verified archive or a live managed root, answering one request at a time. The layer
// projection of a source scope is shared with the replay export.
#include "live_text.hpp"
#include "scope_archive.hpp"
#include "scope_dir.hpp"
#include "sub0canvas/store.hpp"

#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas::json { class Writer; }

namespace sub0canvas::io {

inline constexpr std::string_view kEventProviderSchema = "canvas-event-provider-1";

/// Where a live provider reads: a managed root, and optionally the scope whose retained source publications it serves and a directory of text feeds.
struct LiveEventsOptions
{
    std::filesystem::path root{}, feeds{};
    std::string sourceScope{};
};

class EventProvider
{
public:
    /// The archive is verified and folded once. The error says why it cannot be served.
    [[nodiscard]] static std::expected<std::unique_ptr<EventProvider>, std::string> archive(const std::filesystem::path& directory);
    /// Reads nothing until a request does.
    [[nodiscard]] static std::unique_ptr<EventProvider> live(const LiveEventsOptions& options);
    ~EventProvider();

    /// One request, one response; every failure is a structured error.
    [[nodiscard]] std::string handle(std::string_view request);

private:
    struct State;
    explicit EventProvider(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

/// The layers one source scope contributes, as of the last head they were projected at.
struct ScopedLayerProjection
{
    explicit ScopedLayerProjection(std::vector<Event> events);

    Store owned;
    std::string sequence, version;
    std::expected<std::string, std::string> layers;
};

/// Writes `layerCut` for `head` (projected again only when the head moved), or `layerCut:null` and why. Left out when its version is `previous`.
/// `read` returns the source snapshot at `head`, empty when it is unavailable.
void writeLayerCut(json::Writer& w, std::string_view head, ScopedLayerProjection& projection, const Store& authority, std::string_view scope,
                   const std::function<std::string()>& read, std::string_view previous = {});

}  // namespace sub0canvas::io
