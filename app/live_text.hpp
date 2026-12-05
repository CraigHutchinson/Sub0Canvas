#pragma once
// Local growing-text provider binding. The durable store remains the authority for visibility.
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas {
class Store;
namespace json { class Writer; }
}

namespace sub0canvas::app {

struct LiveTextChannel
{
    std::string file;
    std::int64_t start = 0;
};

struct LiveTextFeed
{
    std::string key, label, subject, phase, recordDocument, recordLayer;
    std::optional<LiveTextChannel> thinking, answer;
    std::optional<std::int64_t> used, limit;
};

/// Validate the local index once per byte change. Policy is checked separately for each read.
class LiveTextIndex
{
public:
    void refresh(const std::filesystem::path& directory);
    [[nodiscard]] std::span<const LiveTextFeed> feeds() const { return feeds_; }

private:
    std::string input_;
    std::vector<LiveTextFeed> feeds_;
};

/// Check both the live feed's authorizing subject and its durable record key.
[[nodiscard]] bool visibleLiveTextFeed(const LiveTextFeed& feed, const Store& store, std::span<const std::string> hiddenPrefixes);

/// Emit a bounded suffix of each channel. The caller supplies the last confirmed byte offsets.
void writeLiveTextPage(json::Writer& out, const std::filesystem::path& directory, const LiveTextFeed& feed,
                       std::int64_t thinkingOffset, std::int64_t answerOffset);

}  // namespace sub0canvas::app
