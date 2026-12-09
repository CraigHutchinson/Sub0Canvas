#include "browse_query.hpp"

#include "fold_tool.hpp"
#include "document_config.hpp"

#include "block_json.hpp"
#include "envelope.hpp"
#include "text_chunk.hpp"

#include <algorithm>
#include <cstdint>
#include <format>
#include <optional>
#include <vector>

namespace sub0canvas::io {
namespace {

using envelope::Failure;

constexpr std::size_t kKept = 4;              ///< parsed files, so `file` then `blocks` reads once
constexpr std::size_t kIssued = 100'000;      ///< content ids remembered; past it they are forgotten and a client asks by path again
constexpr std::string_view kOps = "info, tree, file, blocks";

std::int64_t num(std::size_t v) { return static_cast<std::int64_t>(v); }

std::string join(std::string_view folder, std::string_view name)
{
    return folder.empty() ? std::string(name) : std::string(folder) + '/' + std::string(name);
}

}  // namespace

struct BrowseQuery::Request : envelope::Common
{
    std::string path, cursor, textId;
    std::optional<std::int64_t> limit, offset, maxBytes;
    std::vector<std::string> have;
    bool hasPath = false;
};

BrowseQuery::BrowseQuery(BrowseSession session, std::string backend, QueryPolicy policy)
    : session_(std::move(session)), backend_(std::move(backend)), policy_(std::move(policy))
{
}

std::expected<std::string, std::string> BrowseQuery::fold(std::string_view request)
{
    if (!session_.refresh()) return std::unexpected("the working tree cannot be read");
    return foldTreeToolJson(session_.documents(), session_.documentsRevision(), request);
}

std::string BrowseQuery::handle(std::string_view text)
{
    const auto refuse = [](const std::string& op, const std::string& id, const Failure& f) {
        return envelope::errorResponse(kQuerySchema, op, id, f);
    };
    if (text.size() > policy_.maxRequestBytes) return refuse({}, {}, {"too-large", "", "request over maxRequestBytes"});
    Request r;
    try {
        envelope::parse(text, kQuerySchema, r, [&](const std::string& key, simdjson::ondemand::value v) {
            if (key == "path") { r.path = envelope::stringValue(v, key); r.hasPath = true; }
            else if (key == "cursor") r.cursor = envelope::stringValue(v, key);
            else if (key == "textId") r.textId = envelope::stringValue(v, key);
            else if (key == "limit") r.limit = envelope::wholeValue(v, key);
            else if (key == "offset") r.offset = envelope::wholeValue(v, key);
            else if (key == "maxBytes") r.maxBytes = envelope::wholeValue(v, key);
            else if (key == "have") r.have = envelope::stringList(v, key, policy_.maxHave);
            else if (key == "session" || key == "view") (void)envelope::stringValue(v, key);   // how a server found this source
            else if (key == "revision") throw Failure{"bad-request", key, "a view has one pin: open another to read elsewhere"};
            else return false;
            return true;
        });
        if (r.op.empty()) return refuse({}, r.idJson, {"bad-request", "op", std::format("required; one of {}", kOps)});
        if (policy_.unknownFields == UnknownFields::reject && !r.unknown.empty())
            return refuse(r.op, r.idJson, {"unknown-field", r.unknown.front(), "this server does not know the member (policy: reject)"});
        // A working tree is read again for each request, and only where the request looks.
        std::string looks = r.path;
        if (r.op == "file" && !r.hasPath) {
            if (const auto known = issued_.find(r.textId); known != issued_.end()) looks = known->second;
        } else if (r.op != "tree" && !r.hasPath) {
            looks = app::kDocumentConfigPath;   // `info`, and what is refused: only where `HEAD` is
        }
        if (!session_.refresh(looks)) return refuse(r.op, r.idJson, {"not-available", "view", "the working tree cannot be read"});
        return answer(r);
    } catch (const Failure& f) {
        return refuse(r.op, r.idJson, f);
    } catch (const simdjson::simdjson_error& e) {
        return refuse({}, {}, {"bad-request", "", std::string{"not a JSON object: "} + simdjson::error_message(e.error())});
    }
}

app::GitEntry BrowseQuery::find(std::string_view path)
{
    if (path.empty() || !BrowseSession::validPath(path)) throw Failure{"bad-request", "path", "a path from the repository's root"};
    auto found = session_.entry(path);
    if (!found) throw Failure{"not-available", "path", "this clone does not hold the folder"};
    if (!*found) throw Failure{"not-found", "path", std::format("no file {}", path)};
    return std::move(**found);
}

const BrowseFile& BrowseQuery::load(const std::string& path, std::string& textId)
{
    const app::GitEntry entry = find(path);
    if (entry.folder) throw Failure{"not-found", "path", std::format("{} is a folder", path)};
    textId = session_.textIdOf(path, entry);
    if (issued_.size() >= kIssued) issued_.clear();
    issued_.insert_or_assign(entry.oid, path);
    issued_.insert_or_assign(textId, path);
    // A reading is kept for as long as it is the same text from the same place.
    const std::string key = std::format("{}\n{}\n{}", textId, session_.revisionOf(path), path);
    if (const auto at = std::ranges::find(kept_, key, &std::pair<std::string, BrowseFile>::first); at != kept_.end()) {
        kept_.splice(kept_.begin(), kept_, at);
        return kept_.front().second;
    }
    BrowseFile file = session_.fileAt(path, entry.oid);
    if (file.status == BrowseFileStatus::unavailable) throw Failure{"not-available", "path", "this clone does not hold the file"};
    textId = file.textId;   // of a working tree, what was read just now, which may be newer than what was looked up
    issued_.insert_or_assign(textId, path);
    kept_.emplace_front(std::format("{}\n{}\n{}", textId, session_.revisionOf(path), path), std::move(file));
    if (kept_.size() > kKept) kept_.pop_back();
    return kept_.front().second;
}

std::string BrowseQuery::answer(const Request& r)
{
    json::Writer w;
    const auto begin = [&] {
        envelope::open(w, kQuerySchema, r);
        w.key("at").beginObject().kv("revisionId", session_.revision());
        if (session_.worktree()) w.kvBool("worktree", true);
        w.endObject();
    };
    const auto finish = [&] {
        envelope::close(w, r, policy_.unknownFields == UnknownFields::echo);
        return w.take();
    };
    const auto full = [&] { return w.view().size() >= policy_.maxResponseBytes; };

    if (r.op == "info") {
        begin();
        w.key("ops").beginArray();
        for (const char* op : {"info", "tree", "file", "blocks"}) w.str(op);
        w.endArray().kvRaw("policy", queryPolicyJson(policy_)).kv("maxFileBytes", num(BrowseSession::kMaxFileBytes));
        const auto stats = session_.stats();
        w.kv("revisionId", session_.revision()).kv("backend", backend_).key("stats").beginObject()
            .kv("gitCommands", num(stats.gitCommands)).kv("oidReads", num(stats.oidReads))
            .kv("pathReads", num(stats.pathReads)).kv("entriesListed", num(stats.entriesListed)).endObject();
        return finish();
    }
    if (r.op == "tree") {
        if (!BrowseSession::validPath(r.path)) throw Failure{"bad-request", "path", "a folder from the repository's root"};
        if (!r.path.empty() && !find(r.path).folder) throw Failure{"not-a-folder", "path", std::format("{} is a file", r.path)};
        // Folders by name, then files by name; the cursor is the last name sent and says which of the two it was.
        bool folders = true;
        std::string_view after;
        if (!r.cursor.empty()) {
            if (r.cursor.size() < 3 || (!r.cursor.starts_with("d:") && !r.cursor.starts_with("f:"))) throw Failure{"bad-cursor", "cursor", "use a `next` this server issued"};
            folders = r.cursor.front() == 'd';
            after = std::string_view(r.cursor).substr(2);
        }
        const auto listed = session_.entries(r.path);
        if (!listed) throw Failure{"not-available", "path", "this clone does not hold the folder"};
        begin();
        w.kv("path", r.path);
        const std::size_t limit = envelope::pageLimit(w, r.limit, policy_.tree.defaultItems, policy_.tree.maxItems);
        w.key("entries").beginArray();
        std::size_t sent = 0;
        std::optional<std::string> next;
        std::string last;
        for (;;) {
            auto at = after.empty() ? listed->begin() : std::ranges::upper_bound(*listed, after, {}, &app::GitEntry::name);
            for (; at != listed->end() && !next; ++at) {
                if (at->folder != folders) continue;
                if (sent >= limit || (sent > 0 && full())) { next = last; break; }
                w.beginObject().kv("name", at->name).kv("kind", at->folder ? "folder" : "file");
                if (!at->folder) {
                    w.kv("textId", at->oid).kv("revisionId", session_.revisionOf(join(r.path, at->name)));
                    if (issued_.size() >= kIssued) issued_.clear();
                    issued_.insert_or_assign(at->oid, join(r.path, at->name));
                }
                w.endObject();
                last = std::string(folders ? "d:" : "f:") + at->name;
                ++sent;
            }
            if (next || !folders) break;
            folders = false;
            after = {};
        }
        w.endArray();
        envelope::next(w, next);
        return finish();
    }
    if (r.op == "file") {
        if (r.hasPath != r.textId.empty()) throw Failure{"bad-request", r.hasPath ? "textId" : "path", "give a path or a textId, not both and not neither"};
        std::string path = r.path;
        if (!r.hasPath) {
            const auto known = issued_.find(r.textId);
            if (known == issued_.end()) throw Failure{"not-found", "textId", "not a content id this session has listed"};
            path = known->second;
        }
        std::string textId;
        const BrowseFile& file = load(path, textId);
        // Asked by content: the text now there must be the one asked for (or the one the listing named it by, where a checkout converts line endings).
        if (!r.hasPath && r.textId != textId && r.textId != find(path).oid) throw Failure{"not-found", "textId", "that text is gone: ask by path"};
        begin();
        if (r.hasPath) w.kv("path", path).kv("revisionId", session_.revisionOf(path));
        w.kv("textId", textId).kv("bytes", num(file.bytes));
        if (std::ranges::find(r.have, textId) != r.have.end()) w.kvBool("have", true);
        else if (file.status == BrowseFileStatus::binary) w.kvBool("binary", true);
        else if (file.status == BrowseFileStatus::oversized) w.kvBool("oversized", true);
        else {
            const std::size_t offset = r.offset ? static_cast<std::size_t>(*r.offset) : 0;
            if (offset > file.text.size()) throw Failure{"bad-request", "offset", std::format("past the end of the text ({} bytes)", file.text.size())};
            if (chunk::splitsCharacter(file.text, offset)) throw Failure{"bad-request", "offset", "splits a character: use a `next` this server issued"};
            std::size_t most = policy_.maxTextBytes;
            if (r.maxBytes) most = std::min(most, std::max<std::size_t>(1, static_cast<std::size_t>(*r.maxBytes)));
            const std::size_t end = chunk::end(file.text, offset, most);
            const auto piece = std::string_view(file.text).substr(offset, end - offset);
            w.kv("offset", num(offset)).kv("length", num(piece.size())).kv("text", piece).key("next");
            if (end < file.text.size()) w.num(num(end));
            else w.null();
        }
        return finish();
    }
    if (r.op == "blocks") {
        if (!r.hasPath) throw Failure{"bad-request", "path", "required"};
        std::string textId;
        const BrowseFile& file = load(r.path, textId);
        begin();
        w.kv("path", r.path).kv("textId", textId).kv("total", num(file.blocks.size()));
        if (file.status == BrowseFileStatus::binary) w.kvBool("binary", true);
        if (file.status == BrowseFileStatus::oversized) w.kvBool("oversized", true);
        if (!file.support.empty()) w.kv("language", file.language).kv("support", file.support);
        const std::size_t limit = envelope::pageLimit(w, r.limit, policy_.blocks.defaultItems, policy_.blocks.maxItems);
        std::size_t at = r.cursor.empty() ? 0 : envelope::tokenNumber(r.cursor);
        if (at > file.blocks.size()) throw Failure{"bad-cursor", "cursor", "past the end of the blocks"};
        w.key("entries").beginArray();
        std::size_t sent = 0;
        std::optional<std::string> next;
        for (; at < file.blocks.size(); ++at) {
            if (sent >= limit || (sent > 0 && full())) { next = std::to_string(at); break; }
            const BrowseBlock& block = file.blocks[at];
            w.beginObject();
            projection::writeBlockMembers(w, Block{block.id, file.path, block.name, block.signature, block.first, block.last});
            w.kv("reference", block.reference);
            if (block.id.starts_with("fold:")) w.kvBool("fold", true);
            w.endObject();
            ++sent;
        }
        w.endArray();
        envelope::next(w, next);
        return finish();
    }
    for (const std::string_view other : {"coverage", "revisions", "layers", "layer", "backlinks", "link-report", "events", "activity"})
        if (r.op == other) throw Failure{"not-available", "op", "the Git source does not answer it"};
    throw Failure{"unknown-op", "op", std::format("one of {}", kOps)};
}

}  // namespace sub0canvas::io
