#include "git_ref_document.hpp"

#include "document_config.hpp"

#include "git_source.hpp"

#include "json_util.hpp"

#include <sub0canvas/canvas_events.hpp>
#include <sub0canvas/content_id.hpp>

#include <algorithm>
#include <filesystem>
#include <format>
#include <random>
#include <thread>

namespace sub0canvas::app {

namespace {

constexpr int kCutAttempts = 20;

std::string trimmed(std::string s)
{
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return s;
}

/// Takes `path`, waiting up to `wait` while another process holds it.
std::expected<sub0platform::FileLock, std::string> takeLock(const std::filesystem::path& path, std::chrono::milliseconds wait)
{
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    const auto until = std::chrono::steady_clock::now() + wait;
    for (;;) {
        auto taken = sub0platform::FileLock::tryExclusive(path);
        if (!taken) return std::unexpected(std::format("cannot open the lock {}", path.string()));
        if (taken->has_value()) return std::move(**taken);
        if (std::chrono::steady_clock::now() >= until) return std::unexpected(std::format("another process holds the lock {}", path.string()));
        std::this_thread::sleep_for(std::chrono::milliseconds{50});
    }
}

/// The key a link event points at; empty when its payload names none.
std::string linkTarget(const std::string& payload)
{
    std::string key;
    try {
        json::withObject(payload, [&](simdjson::ondemand::object& object) {
            for (auto field : object)
                if (json::keyOf(field) == "key") key = json::toString(field.value());
        });
    } catch (const simdjson::simdjson_error&) {
        key.clear();
    }
    return key;
}

}  // namespace

std::expected<std::string, std::string> GitBodyStore::put(std::string_view body)
{
    const auto out = runGit(repo_, {"hash-object", "-w", "--stdin", "--no-filters"}, body);
    const std::string id = contentId(body);
    if (!out || trimmed(*out) != id) return std::unexpected("git did not keep the body as " + id + " (a SHA-1 repository is needed)");
    return id;
}

std::optional<std::string> GitBodyStore::get(std::string_view id) const
{
    if (id.size() != 40 || id.find_first_not_of("0123456789abcdef") != std::string_view::npos) return std::nullopt;
    auto out = runGit(repo_, {"cat-file", "blob", std::string{id}});
    if (!out || contentId(*out) != id) return std::nullopt;
    return std::move(*out);
}

std::expected<std::string, std::string> gitCommonDir(const std::string& repo)
{
    const auto out = runGit(repo, {"rev-parse", "--git-common-dir"});
    if (!out) return std::unexpected(std::format("{} is not a git repository", repo));
    std::filesystem::path path = trimmed(*out);
    if (path.is_relative()) path = std::filesystem::path(repo) / path;
    return path.lexically_normal().string();
}

std::expected<GitRefDocument, std::string> GitRefDocument::open(const std::string& repo, std::string name)
{
    auto common = gitCommonDir(repo);
    if (!common) return std::unexpected(common.error());
    if (name.empty()) name = documentConfigAt(repo, "HEAD").document;
    if (name.empty()) name = "main";
    const std::string encoded = encodeRefName(name);
    json::Writer meta;
    meta.beginObject().kv("document", name).key("producers").beginObject().kv("sub0canvas", SUB0CANVAS_VERSION).endObject().endObject();
    const std::string text = meta.take();
    return GitRefDocument(repo, std::move(*common), std::move(name), GitRefLog(repo, "refs/sub0canvas/" + encoded, text),
                          GitRefLog(repo, "refs/sub0canvas-local/" + encoded, text));
}

std::expected<WriterId, std::string> GitRefDocument::writer(const std::string& actor, bool create)
{
    auto read = [&] {
        const auto out = runGit(repo_, {"config", "--local", "--get", "sub0canvas.cloneId"});   // exit 1, so nullopt, when it is not set
        return out ? trimmed(*out) : std::string{};
    };
    std::string id = read();
    if (id.empty() && create) {
        // Made once: two first commands at the same time must not each write their own.
        auto held = takeLock(std::filesystem::path(commonDir_) / "sub0canvas" / "clone-id.lock", std::chrono::seconds{10});
        if (!held) return std::unexpected(held.error());
        id = read();
        if (id.empty()) {
            std::random_device random;
            id = std::format("c-{:08x}{:08x}", random(), random());
            if (!runGit(repo_, {"config", "--local", "sub0canvas.cloneId", id})) return std::unexpected("cannot keep the clone's id in the git configuration");
        }
    }
    return WriterId{id, actor};
}

std::expected<sub0platform::FileLock, std::string> GitRefDocument::lock(const std::string& actor, std::chrono::milliseconds wait) const
{
    return takeLock(std::filesystem::path(commonDir_) / "sub0canvas" / (encodeRefName(name_) + "." + encodeRefName(actor) + ".lock"), wait);
}

std::expected<sub0platform::FileLock, std::string> GitRefDocument::lockWorktree(std::chrono::milliseconds wait) const
{
    return takeLock(std::filesystem::path(commonDir_) / "sub0canvas" / "worktree.lock", wait);
}

std::expected<std::vector<Event>, std::string> GitRefDocument::replay(const std::function<void()>& betweenReadings)
{
    auto reading = [&]() -> std::expected<std::pair<RefTips, RefTips>, std::string> {
        auto a = shared_.tips();
        if (!a) return std::unexpected(a.error());
        auto b = local_.tips();
        if (!b) return std::unexpected(b.error());
        return std::pair{std::move(*a), std::move(*b)};
    };
    auto before = reading();
    if (!before) return std::unexpected(before.error());
    for (int attempt = 0; attempt < kCutAttempts; ++attempt) {
        if (attempt == 0 && betweenReadings) betweenReadings();
        auto after = reading();
        if (!after) return std::unexpected(after.error());
        if (*after != *before) {   // something moved: these two readings are not one instant
            before = std::move(after);
            continue;
        }
        auto fromShared = shared_.readAt(after->first);
        if (!fromShared) return std::unexpected(fromShared.error());
        auto fromLocal = local_.readAt(after->second);
        if (!fromLocal) return std::unexpected(fromLocal.error());
        std::vector<Event> events;
        events.reserve(fromShared->size() + fromLocal->size());
        for (StreamRecord& r : *fromShared) events.push_back(std::move(r.event));
        privateSubjects_.clear();
        for (StreamRecord& r : *fromLocal) {
            if (r.event.kind.starts_with("item.")) privateSubjects_.insert(r.event.subject);
            events.push_back(std::move(r.event));
        }
        std::ranges::stable_sort(events, [](const Event& a, const Event& b) { return eventOrder(a, b) < 0; });
        sharedRead_ = std::move(after->first);
        localRead_ = std::move(after->second);
        return events;
    }
    return std::unexpected("the log kept moving while it was read: try again");
}

std::expected<std::vector<Event>, std::string> GitRefDocument::refresh()
{
    auto tips = shared_.tipsWith(local_);
    if (!tips) return std::unexpected(tips.error());
    auto& [shared, local] = *tips;
    auto fromShared = shared_.readSince(shared, sharedRead_);
    if (!fromShared) return std::unexpected(fromShared.error());
    auto fromLocal = local_.readSince(local, localRead_);
    if (!fromLocal) return std::unexpected(fromLocal.error());
    std::vector<Event> events;
    for (StreamRecord& r : *fromShared) events.push_back(std::move(r.event));
    for (StreamRecord& r : *fromLocal) {
        if (r.event.kind.starts_with("item.")) privateSubjects_.insert(r.event.subject);
        events.push_back(std::move(r.event));
    }
    std::ranges::stable_sort(events, [](const Event& a, const Event& b) { return eventOrder(a, b) < 0; });
    sharedRead_ = std::move(shared);
    localRead_ = std::move(local);
    return events;
}

void GitRefDocument::holdAppended()
{
    const auto advance = [](RefTips& read, const Appended& wrote) {
        if (wrote.commit.empty()) return;
        // Only straight on from what was read: anything between would be skipped.
        const auto at = read.find(wrote.ref);
        if (at == read.end() ? wrote.parent.empty() : at->second == wrote.parent) read[wrote.ref] = wrote.commit;
    };
    advance(sharedRead_, shared_.appended());
    advance(localRead_, local_.appended());
}

std::expected<bool, std::string> GitRefDocument::append(const WriterId& writer, const std::vector<Event>& batch, bool keepLocal)
{
    // Which items are private is settled before any event is placed: one written to the private store now, and one that links to a private item (a reply
    // to a private comment carries its title and anchor, and its put comes before the link that says so).
    for (const Event& e : batch) {
        if (!e.kind.starts_with("item.")) continue;
        if (keepLocal || (e.kind.starts_with("item.link") && privateSubjects_.contains(linkTarget(e.payload)))) privateSubjects_.insert(e.subject);
    }
    std::vector<Event> toShared, toLocal;
    std::set<std::string> texts;
    std::vector<Event> receipts;
    bool keptBack = false;
    for (const Event& e : batch) {
        if (e.kind.starts_with("command.")) {
            receipts.push_back(e);
            continue;
        }
        const bool source = e.kind.starts_with("canvas.");
        if (e.kind == kCanvasEditKind) {
            const auto edit = parseCanvasEdit(e.payload);
            if (!edit) return std::unexpected("refused: " + edit.error());
            if (!edit->base.empty()) texts.insert(edit->base);
            if (edit->ops.empty()) texts.insert(edit->result);
        }
        const bool hidden = privateSubjects_.contains(e.subject);
        keptBack = keptBack || (!keepLocal && hidden && e.kind.starts_with("item."));
        (keepLocal || source || e.kind.starts_with("sub.") || hidden ? toLocal : toShared).push_back(e);
    }
    // A receipt shares the commit of what it records: in the shared store only when everything it records is there.
    auto& withReceipts = keepLocal || !toLocal.empty() || toShared.empty() ? toLocal : toShared;
    withReceipts.insert(withReceipts.end(), receipts.begin(), receipts.end());
    if (auto done = local_.append(writer, toLocal, texts); !done) return std::unexpected(done.error());   // first: it is the one that can refuse a text
    if (auto done = shared_.append(writer, toShared); !done) return std::unexpected(done.error());
    return keptBack;
}

}  // namespace sub0canvas::app
