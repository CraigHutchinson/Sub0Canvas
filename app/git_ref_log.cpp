#include "git_ref_log.hpp"

#include "event_log_codec.hpp"
#include "cli_util.hpp"
#include "git_source.hpp"

#include "event_json.hpp"
#include "json_util.hpp"

#include <cstdint>
#include <sub0canvas/git_plumbing.hpp>
#include <sub0platform/file.hpp>

#include <algorithm>
#include <array>
#include <filesystem>
#include <format>
#include <optional>

namespace sub0canvas::app {

namespace {

constexpr std::string_view kFormat = "fabric-ref-1", kShape = "canvas-event-1", kOrder = "lamport";

/// The fixed tool identity of every commit (the commits may be published, so never a person's name or address).
constexpr std::string_view kIdentity = "sub0fabric <tool@sub0fabric.invalid>";

std::vector<std::string_view> lines(std::string_view text)
{
    std::vector<std::string_view> out;
    for (std::size_t pos = 0; pos < text.size();) {
        std::size_t nl = text.find('\n', pos);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view line = text.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (!line.empty()) out.push_back(line);
        pos = nl + 1;
    }
    return out;
}

/// What one commit holds.
struct Segment
{
    WriterId writer;
    std::uint64_t first = 0;
    std::vector<Event> events;
};

std::expected<Segment, std::string> parseSegment(std::string_view header, std::string_view records, const std::string& commit)
{
    auto damage = [&](std::string_view what) { return std::unexpected(std::format("damaged: commit {}: {}", commit, what)); };
    Segment out;
    bool formatOk = false, shapeOk = false, orderOk = false, haveWriter = false, haveFirst = false;
    try {
        json::withObject(header, [&](simdjson::ondemand::object& obj) {
            for (auto f : obj) {
                const std::string_view k = json::keyOf(f);
                auto v = f.value();
                if (k == "format") formatOk = json::toString(v) == kFormat;
                else if (k == "shape") shapeOk = json::toString(v) == kShape;
                else if (k == "order") orderOk = json::toString(v) == kOrder;
                else if (k == "first") { out.first = v.get_uint64(); haveFirst = true; }
                else if (k == "writer") haveWriter = readWriter(v.value(), out.writer);
            }
        });
    } catch (const simdjson::simdjson_error&) {
        return damage("segment.json is not a JSON object");
    }
    if (!formatOk || !shapeOk || !orderOk || !haveWriter || !haveFirst) return damage("segment.json is not a fabric-ref-1 header of canvas-event-1 records");
    auto events = parseEventLines(records);
    if (!events) return damage("records.ndjson " + events.error());
    if (events->empty()) return damage("a commit without records");
    for (const Event& e : *events)
        if (e.writer != out.writer) return damage("a record of another writer");
    out.events = std::move(*events);
    return out;
}

/// The blobs of `<commit>:<name>` requests; every one must be there.
std::expected<std::vector<std::string>, std::string> catFiles(const std::string& repo, const std::vector<std::string>& requests)
{
    auto texts = catFileBatch(repo, requests);
    if (!texts) return std::unexpected(texts.error());
    std::vector<std::string> out;
    for (std::size_t i = 0; i < texts->size(); ++i) {
        FileText& t = (*texts)[i];
        if (t.presence != Presence::present) return std::unexpected(std::format("damaged: {} is missing", requests[i]));
        out.push_back(std::move(t.text));
    }
    return out;
}

/// Removes the reports `git fast-import` left of streams on `branch`: it writes one into the git directory whenever it refuses its input.
void removeCrashReports(const std::string& repo, std::string_view branch)
{
    const auto dir = runGit(repo, {"rev-parse", "--absolute-git-dir"});
    if (!dir || lines(*dir).size() != 1) return;
    std::error_code error;
    const std::string_view at = lines(*dir).front();
    for (const auto& entry : std::filesystem::directory_iterator(utf8Path(at), error)) {
        if (!portablePath(entry.path().filename()).starts_with("fast_import_crash_")) continue;
        const auto report = sub0platform::readFile(entry.path());
        if (report && report->find(branch) != std::string::npos) std::filesystem::remove(entry.path(), error);
    }
}

/// One commit of `files` (path to content) and `blobs` (under `bodies/`) on `parent` (empty: a root), written by one `git fast-import`; its id. No ref
/// moves: the stream resets the branch it builds on, so the caller moves the ref itself. A blob the repository does not hold refuses it, and the report
/// git then leaves in its directory is removed.
std::expected<std::string, std::string> writeCommit(const std::string& repo, const std::string& parent,
                                                    const std::array<std::pair<std::string_view, std::string_view>, 2>& files,
                                                    const std::set<std::string>& blobs)
{
    constexpr std::string_view kScratch = "refs/sub0canvas-scratch/batch", kMessage = "log batch\n";
    std::string stream = std::format("commit {}\nmark :1\ncommitter {} now\ndata {}\n{}", kScratch, kIdentity, kMessage.size(), kMessage);
    if (!parent.empty()) stream += std::format("from {}\n", parent);
    stream += "deleteall\n";
    for (const std::string& id : blobs) stream += std::format("M 100644 {0} bodies/{0}\n", id);
    for (const auto& [path, content] : files) {
        stream += std::format("M 100644 inline {}\ndata {}\n", path, content.size());
        stream += content;
        stream += '\n';
    }
    stream += std::format("\nget-mark :1\nreset {}\n\n", kScratch);
    // Loose objects, as git's own commands leave them, whatever the repository is configured to keep as a pack.
    const auto out = runGit(repo, {"-c", "fastimport.unpackLimit=100", "fast-import", "--quiet", "--date-format=now"}, stream);
    if (!out) {
        removeCrashReports(repo, kScratch);
        return std::unexpected("refused: the batch could not be written (a body it names may not be held)");
    }
    const auto got = lines(*out);
    if (got.size() != 1 || !isGitOid(got.front())) return std::unexpected("git fast-import printed no commit id");
    return std::string{got.front()};
}

}  // namespace

std::string encodeRefName(std::string_view id)
{
    static constexpr std::string_view kHex = "0123456789abcdef";
    if (id.empty()) return "_";
    auto escape = [](std::string& out, char c) {
        const auto byte = static_cast<unsigned char>(c);
        out += '_';
        out += kHex[byte >> 4];
        out += kHex[byte & 15];
    };
    std::string out;
    for (const char c : id) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-') out += c;
        else escape(out, c);
    }
    // The names Windows reserves for devices, whatever the case: only the lower-case forms can reach here unescaped.
    static constexpr std::array<std::string_view, 4> kDevices{"con", "prn", "aux", "nul"};
    const bool numbered = out.size() == 4 && (out.starts_with("com") || out.starts_with("lpt")) && out[3] >= '0' && out[3] <= '9';
    if (numbered || std::ranges::find(kDevices, out) != kDevices.end()) {
        std::string escaped;
        escape(escaped, out.front());
        return escaped + out.substr(1);
    }
    return out;
}

namespace {

/// The streams under `prefix` among `for-each-ref`'s lines.
std::expected<RefTips, std::string> tipsUnder(std::string_view listing, const std::string& prefix)
{
    RefTips tips;
    for (const std::string_view line : lines(listing)) {   // `<oid> <type>\t<ref>`
        const std::size_t space = line.find(' '), tab = line.find('\t');
        if (space == std::string_view::npos || tab == std::string_view::npos) return std::unexpected("git for-each-ref: an unexpected line");
        const std::string_view ref = line.substr(tab + 1);
        if (!ref.starts_with(prefix + "/")) continue;
        const std::string_view below = ref.substr(prefix.size() + 1);
        if (std::ranges::count(below, '/') != 1) continue;   // a stream is at exactly <namespace>/<writer>
        // `rev-list` of anything but a commit succeeds and lists nothing: a damaged stream would read as one that holds nothing.
        if (line.substr(space + 1, tab - space - 1) != "commit") return std::unexpected(std::format("damaged: {}: it does not name a commit", ref));
        tips.emplace(std::string{ref}, std::string{line.substr(0, space)});
    }
    return tips;
}

}  // namespace

std::string GitRefLog::refOf(const WriterId& writer) const { return prefix_ + "/" + encodeRefName(writer.ns) + "/" + encodeRefName(writer.writer); }

std::expected<RefTips, std::string> GitRefLog::tips() const
{
    const auto out = runGit(repo_, {"for-each-ref", "--", prefix_ + "/"});
    if (!out) return std::unexpected("git for-each-ref failed: is this a git repository?");
    return tipsUnder(*out, prefix_);
}

std::expected<std::pair<RefTips, RefTips>, std::string> GitRefLog::tipsWith(const GitRefLog& other) const
{
    const auto out = runGit(repo_, {"for-each-ref", "--", prefix_ + "/", other.prefix_ + "/"});
    if (!out) return std::unexpected("git for-each-ref failed: is this a git repository?");
    auto mine = tipsUnder(*out, prefix_);
    if (!mine) return std::unexpected(mine.error());
    auto theirs = tipsUnder(*out, other.prefix_);
    if (!theirs) return std::unexpected(theirs.error());
    return std::pair{std::move(*mine), std::move(*theirs)};
}

std::expected<void, std::string> GitRefLog::append(const WriterId& writer, std::span<const Event> batch, const std::set<std::string>& blobs)
{
    if (batch.empty()) return {};
    std::string records;
    for (const Event& e : batch) {
        if (e.writer != writer) return std::unexpected("refused: the batch holds another writer's event");
        const auto line = eventLine(e);
        if (!line) return std::unexpected("refused: " + line.error());
        records += *line;
    }
    const std::string ref = refOf(writer);
    const auto now = tips();
    if (!now) return std::unexpected(now.error());
    std::string parent;
    std::uint64_t first = 0;
    if (const auto it = now->find(ref); it != now->end() && it->second == appended_.commit && appended_.ref == ref) {
        parent = it->second;   // as this left it, and a commit never changes
        first = appended_.records;
    } else if (it != now->end()) {
        parent = it->second;
        const auto held = catFiles(repo_, {parent + ":segment.json", parent + ":records.ndjson"});
        if (!held) return std::unexpected(held.error());
        const auto segment = parseSegment((*held)[0], (*held)[1], parent);
        if (!segment) return std::unexpected(segment.error());
        if (segment->writer != writer) return std::unexpected(std::format("damaged: {} holds another writer's stream", ref));
        first = segment->first + segment->events.size();
    }

    json::Writer w;
    w.beginObject().kv("format", kFormat).kv("shape", kShape).kv("order", kOrder);
    w.key("writer");
    writeWriter(w, writer);
    w.kv("first", first);
    if (!meta_.empty()) w.kvRaw("meta", meta_);
    w.endObject();

    for (const std::string& id : blobs)
        if (!isGitOid(id)) return std::unexpected("refused: a body is not an object id");
    const std::string header = w.take();
    const auto commit = writeCommit(repo_, parent, {{{"records.ndjson", records}, {"segment.json", header}}}, blobs);
    if (!commit) return std::unexpected(commit.error());

    if (beforeSwap_) beforeSwap_();
    // Compare-and-swap: the ref must still be where it was read (all zeros: it must not exist).
    const std::string expected = parent.empty() ? std::string(commit->size(), '0') : parent;
    if (!runGit(repo_, {"update-ref", ref, *commit, expected}))
        return std::unexpected(std::format("refused: {} moved while this batch was written: read again and retry", ref));
    appended_ = {ref, parent, *commit, first + batch.size()};
    return {};
}

std::expected<std::vector<StreamRecord>, std::string> GitRefLog::readAt(const RefTips& tips, const StreamCursor& cursor) const
{
    // Each stream's commits, oldest first, then every file in one cat-file process.
    std::vector<std::pair<std::string, std::vector<std::string>>> streams;
    std::vector<std::string> requests;
    for (const auto& [ref, tip] : tips) {
        if (!isGitOid(tip)) return std::unexpected(std::format("damaged: {}: tip is not a commit id", ref));
        const auto chain = runGit(repo_, {"rev-list", "--parents", "--end-of-options", tip, "--"});
        if (!chain) return std::unexpected(std::format("damaged: {}: its history cannot be read", ref));
        std::vector<std::string> commits;
        for (const std::string_view line : lines(*chain)) {
            if (std::ranges::count(line, ' ') > 1) return std::unexpected(std::format("damaged: {}: a commit with two parents", ref));
            commits.emplace_back(line.substr(0, line.find(' ')));
        }
        std::ranges::reverse(commits);
        for (const std::string& c : commits) {
            requests.push_back(c + ":segment.json");
            requests.push_back(c + ":records.ndjson");
        }
        streams.emplace_back(ref, std::move(commits));
    }

    std::vector<StreamRecord> out;
    std::map<WriterId, std::uint64_t> held;
    if (!requests.empty()) {
        const auto files = catFiles(repo_, requests);
        if (!files) return std::unexpected(files.error());
        std::size_t at = 0;
        for (const auto& [ref, commits] : streams) {
            std::uint64_t position = 0;
            WriterId writer;
            for (std::size_t i = 0; i < commits.size(); ++i, at += 2) {
                auto segment = parseSegment((*files)[at], (*files)[at + 1], commits[i]);
                if (!segment) return std::unexpected(segment.error());
                if (i == 0) writer = segment->writer;
                if (segment->writer != writer || refOf(writer) != ref) return std::unexpected(std::format("damaged: {} holds another writer's records", ref));
                if (segment->first != position) return std::unexpected(std::format("damaged: {}: commit {} does not continue the stream", ref, commits[i]));
                const auto seen = cursor.find(writer);
                const std::uint64_t consumed = seen == cursor.end() ? 0 : seen->second;
                for (Event& e : segment->events)
                    if (++position > consumed) out.push_back({std::move(e), position});
            }
            held[writer] = position;
        }
    }
    for (const auto& [writer, consumed] : cursor) {
        const auto it = held.find(writer);
        if (consumed != 0 && (it == held.end() || consumed > it->second)) return std::unexpected("the cursor is ahead of the store");
    }
    std::ranges::stable_sort(out, [](const StreamRecord& a, const StreamRecord& b) { return eventOrder(a.event, b.event) < 0; });
    return out;
}

std::expected<std::vector<StreamRecord>, std::string> GitRefLog::readSince(const RefTips& tips, const RefTips& before) const
{
    std::vector<StreamRecord> out;
    for (const auto& [ref, tip] : tips) {
        const auto was = before.find(ref);
        if (was != before.end() && was->second == tip) continue;
        const std::string from = was == before.end() ? std::string{} : was->second;
        if (!isGitOid(tip) || (!from.empty() && !isGitOid(from)))
            return std::unexpected(std::format("damaged: {}: tip is not a commit id", ref));
        if (!from.empty() && !runGit(repo_, {"merge-base", "--is-ancestor", "--", from, tip}))
            return std::unexpected(std::format("damaged: {} no longer continues what was read", ref));
        std::vector<std::string> ask{"rev-list", "--parents", "--reverse", "--end-of-options", tip};
        if (!from.empty()) ask.push_back("^" + from);
        ask.push_back("--");
        const auto chain = runGit(repo_, ask);
        if (!chain) return std::unexpected(std::format("damaged: {}: its history cannot be read", ref));
        std::vector<std::string> requests;
        std::vector<std::string> commits;
        for (const std::string_view line : lines(*chain)) {
            if (std::ranges::count(line, ' ') > 1) return std::unexpected(std::format("damaged: {}: a commit with two parents", ref));
            const std::string_view c = line.substr(0, line.find(' '));
            commits.emplace_back(c);
            requests.push_back(std::string{c} + ":segment.json");
            requests.push_back(std::string{c} + ":records.ndjson");
        }
        const auto files = catFiles(repo_, requests);
        if (!files) return std::unexpected(files.error());
        std::optional<std::uint64_t> next = from.empty() ? std::optional<std::uint64_t>{0} : std::nullopt;
        for (std::size_t i = 0; i < commits.size(); ++i) {
            auto segment = parseSegment((*files)[2 * i], (*files)[2 * i + 1], commits[i]);
            if (!segment) return std::unexpected(segment.error());
            if (refOf(segment->writer) != ref) return std::unexpected(std::format("damaged: {} holds another writer's records", ref));
            if (next && segment->first != *next) return std::unexpected(std::format("damaged: {}: commit {} does not continue the stream", ref, commits[i]));
            std::uint64_t position = segment->first;
            for (Event& e : segment->events) out.push_back({std::move(e), ++position});
            next = position;
        }
    }
    for (const auto& [ref, tip] : before)
        if (!tips.contains(ref)) return std::unexpected(std::format("damaged: {} is gone", ref));
    std::ranges::stable_sort(out, [](const StreamRecord& a, const StreamRecord& b) { return eventOrder(a.event, b.event) < 0; });
    return out;
}

std::expected<std::vector<StreamRecord>, std::string> GitRefLog::read(const StreamCursor& cursor) const
{
    const auto now = tips();
    if (!now) return std::unexpected(now.error());
    return readAt(*now, cursor);
}

}  // namespace sub0canvas::app
