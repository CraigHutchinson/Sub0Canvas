#include "serve_host.hpp"

#include "envelope.hpp"
#include "fold_tool.hpp"
#include "review_host.hpp"

#include "sub0canvas/review_commands.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <format>
#include <random>

namespace sub0canvas::io {
namespace {

using envelope::Failure;

constexpr std::string_view kSessionOps = "open, close, view.open, view.close, fold, commands, prepare, edit, presence, peers";
/// The members of a command request that name the asking, not what is asked: they are left out of its digest.
constexpr std::string_view kAsking[] = {"id", "requestId", "confirmation", "session", "view"};
constexpr std::size_t kMaxChanges = 256;

std::string randomName()
{
    std::random_device device;
    std::string out;
    for (int i = 0; i < 4; ++i) out += std::format("{:08x}", static_cast<std::uint32_t>(device()));
    return out;
}

std::string textIdOf(simdjson::ondemand::value v)
{
    std::string id;
    for (auto field : v.get_object()) {
        if (json::keyOf(field) != "textId") throw Failure{"bad-request", "base", "an object with textId"};
        id = envelope::stringValue(field.value(), "base");
    }
    return id;
}

std::vector<TextChange> changesOf(simdjson::ondemand::value v)
{
    std::vector<TextChange> out;
    for (auto item : v.get_array()) {
        if (out.size() >= kMaxChanges) throw Failure{"too-large", "ops", std::format("at most {} changes", kMaxChanges)};
        TextChange change;
        std::string op;
        std::int64_t from = -1, to = -1;
        bool quoted = false;
        for (auto field : item.get_object()) {
            const std::string_view key = json::keyOf(field);
            const simdjson::ondemand::value value = field.value();
            if (key == "op") op = envelope::stringValue(value, "ops");
            else if (key == "from") from = envelope::wholeValue(value, "ops");
            else if (key == "to") to = envelope::wholeValue(value, "ops");
            else if (key == "quote") { change.quote = envelope::stringValue(value, "ops"); quoted = true; }
            else if (key == "with") change.with = envelope::stringValue(value, "ops");
            else throw Failure{"bad-request", "ops", std::format("a change has no member {}", key)};
        }
        constexpr std::int64_t kLast = 1 << 30;
        if (op == "replaceLines" && from >= 1 && from <= kLast && to >= 0 && to <= kLast && !quoted) {
            change.from = static_cast<int>(from);
            change.to = static_cast<int>(to);
        } else if (op == "replaceText" && quoted && from < 0 && to < 0) {
            change.kind = TextChange::Kind::replaceText;
        } else {
            throw Failure{"bad-request", "ops", "{op: replaceLines, from, to, with} or {op: replaceText, quote, with}"};
        }
        out.push_back(std::move(change));
    }
    return out;
}

}  // namespace

struct ServeHost::Request : envelope::Common
{
    std::string session, view, repo, pin, backend, request, source, command, requestId, confirmation;
    app::EditAsked edit;
    std::int64_t from = 0, to = 0, ttl = PresenceTable::kMaxTtl;   ///< of `presence`
};

ServeHost::ServeHost(ServeOptions options)
    : options_(std::move(options)), gate_(options_.commands, options_.nonce ? options_.nonce : std::function<std::string()>(randomName))
{
}

std::string ServeHost::handle(std::string_view line)
{
    Request r;
    std::string schema;
    // A refusal is an answer in the caller's protocol, echoing its op and id.
    const auto refuse = [&](const Failure& f) {
        const std::string_view of = schema == kQuerySchema ? kQuerySchema : schema == kReviewSchema ? kReviewSchema
            : schema == kEventProviderSchema ? kEventProviderSchema : schema == kCatalogSchema ? kCatalogSchema : kSessionSchema;
        return envelope::errorResponse(of, r.op, r.idJson, f);
    };
    if (line.size() > options_.maxRequestBytes) return refuse({"too-large", "", "request over maxRequestBytes"});
    try {
        json::withObject(line, [&](simdjson::ondemand::object& object) {
            for (auto field : object)
                if (json::keyOf(field) == "schema") schema = envelope::stringValue(field.value(), "schema");
        });
        if (schema == kCatalogSchema) return catalog(r, line);
        if (schema != kSessionSchema && schema != kQuerySchema && schema != kEventProviderSchema && schema != kReviewSchema)
            return refuse({schema.empty() ? "bad-request" : "unsupported-schema", "schema",
                           std::format("one of {}, {}, {}, {}, {}", kSessionSchema, kQuerySchema, kReviewSchema, kEventProviderSchema, kCatalogSchema)});
        const bool query = schema == kQuerySchema, provider = schema == kEventProviderSchema, review = schema == kReviewSchema;
        envelope::parse(line, schema, r, [&](const std::string& key, simdjson::ondemand::value v) {
            if (key == "session") r.session = envelope::stringValue(v, key);
            else if (key == "view") r.view = envelope::stringValue(v, key);
            else if (key == "source" && provider) r.source = envelope::stringValue(v, key);
            else if (query || provider || review) return true;   // the reader's own members: its `handle` reads them
            else if (key == "repo") r.repo = envelope::stringValue(v, key);
            else if (key == "pin") r.pin = envelope::stringValue(v, key);
            else if (key == "backend") r.backend = envelope::stringValue(v, key);
            else if (key == "request") r.request = std::string(std::string_view(v.raw_json()));
            else if (key == "command") r.command = envelope::stringValue(v, key);
            else if (key == "requestId") r.requestId = envelope::stringValue(v, key);
            else if (key == "confirmation") r.confirmation = envelope::stringValue(v, key);
            else if (key == "path") r.edit.path = envelope::stringValue(v, key);
            else if (key == "base") r.edit.base = textIdOf(v);
            else if (key == "ops") r.edit.changes = changesOf(v);
            else if (key == "from") r.from = envelope::wholeValue(v, key);
            else if (key == "to") r.to = envelope::wholeValue(v, key);
            else if (key == "ttl") r.ttl = envelope::wholeValue(v, key);
            else return false;
            return true;
        });
        if (provider) return events(r.source).handle(line);
        if (review) return reviewRequest(r, line);
        return query ? useView(r).query->handle(line) : sessionRequest(r, line);
    } catch (const Failure& f) {
        return refuse(f);
    } catch (const simdjson::simdjson_error& e) {
        return refuse({"bad-request", "", std::string{"not a JSON object: "} + simdjson::error_message(e.error())});
    } catch (const std::exception& e) {   // out of memory, or a filesystem error: this request fails, the server and its sessions stay
        return refuse({"not-available", "", std::string{"the request could not be answered: "} + e.what()});
    }
}

bool readRequestLine(std::istream& input, std::string& line, std::size_t maxBytes)
{
    line.clear();
    std::streambuf& from = *input.rdbuf();
    for (;;) {
        const int next = from.sbumpc();
        if (next == std::char_traits<char>::eof()) return !line.empty();
        if (next == '\n') return true;
        if (line.size() <= maxBytes) line.push_back(static_cast<char>(next));   // one byte past the bound says it was too long
    }
}

std::string ServeHost::laneOf(std::string_view line) const
{
    if (line.size() > options_.maxRequestBytes) return {};   // refused unread
    std::string schema, op, view;
    try {
        json::withObject(line, [&](simdjson::ondemand::object& object) {
            for (auto field : object) {
                const std::string_view key = json::keyOf(field);
                std::string* into = key == "schema" ? &schema : key == "op" ? &op : key == "view" ? &view : nullptr;
                std::string_view text;
                if (into && !field.value().get_string().get(text)) *into = text;
            }
        });
    } catch (const std::exception&) {
        return "host";   // `handle` refuses it; until then it is treated as what may change something
    }
    if (schema == kSessionSchema && op == "fold") return view.empty() ? std::string{} : "view " + view;
    if (schema == kQuerySchema && !view.empty()) return "view " + view;
    return "host";
}

void ServeHost::useSession(const Request& request)
{
    const std::scoped_lock lock(tables_);
    const auto at = std::ranges::find(sessions_, request.session);
    if (at == sessions_.end()) throw Failure{"not-found", "session", "no such session: open one"};
    sessions_.splice(sessions_.begin(), sessions_, at);
}

ServeHost::View ServeHost::useView(const Request& request)
{
    useSession(request);
    const std::scoped_lock lock(tables_);
    const auto at = std::ranges::find(views_, request.view, &View::id);
    if (at == views_.end() || at->session != request.session) throw Failure{"not-found", "view", "no such view in this session: open one"};
    views_.splice(views_.begin(), views_, at);
    return views_.front();
}

template <class Which>
std::list<ServeHost::View> ServeHost::takeViews(Which&& which)
{
    std::list<View> taken;
    for (auto at = views_.begin(); at != views_.end();) {
        const auto next = std::next(at);
        if (which(*at)) taken.splice(taken.end(), views_, at);
        at = next;
    }
    return taken;
}

void ServeHost::closeSession(const std::string& id)
{
    for (auto& [repo, table] : presence_) table.withdraw(id);
    std::list<View> closed;   // outlives the lock: ending a view may wait for its git process
    const std::scoped_lock lock(tables_);
    closed = takeViews([&](const View& v) { return v.session == id; });
    sessions_.remove(id);
}

EventProvider& ServeHost::events(const std::string& source)
{
    const bool archived = !options_.archive.empty(), live = !options_.live.root.empty();
    if (source.empty() && archived && live) throw Failure{"bad-request", "source", "archive or live: this server has both"};
    if (!source.empty() && source != "archive" && source != "live") throw Failure{"bad-request", "source", "archive or live"};
    const bool wantsArchive = source.empty() ? archived : source == "archive";
    if (wantsArchive ? !archived : !live) throw Failure{"not-available", "source", "this server was not started with that event source"};
    if (!wantsArchive) {
        if (!live_) live_ = EventProvider::live(options_.live);
        return *live_;
    }
    if (!archive_) {
        auto opened = EventProvider::archive(options_.archive);
        if (!opened) throw Failure{"not-available", "source", opened.error()};
        archive_ = std::move(*opened);
    }
    return *archive_;
}

std::string ServeHost::catalog(Request& r, std::string_view line)
{
    std::string actor;
    json::withObject(line, [&](simdjson::ondemand::object& object) {
        for (auto field : object) {
            const std::string_view key = json::keyOf(field);
            if (key == "op") r.op = envelope::stringValue(field.value(), "op");
            else if (key == "id") r.idJson = std::string(std::string_view(field.value().raw_json()));
            else if (key == "actor") actor = envelope::stringValue(field.value(), "actor");
        }
    });
    if (options_.views.empty()) throw Failure{"not-available", "schema", "this server was not started with a catalog: serve --views DIR"};
    if (!options_.actorsVouched) {
        if (!actor.empty()) throw Failure{"bad-request", "actor", "this server speaks for the actor it was started with"};
        actor = options_.actor;
    }
    if (actor.empty()) throw Failure{"not-offered", "schema", "this server was started for nobody: serve --as person/<name>"};
    return catalogRequest(options_.views.string(), actor, line);
}

app::DocumentEditor& ServeHost::editor(const View& view)
{
    const auto found = editors_.find(view.repo);
    if (found != editors_.end()) return found->second;
    return editors_.emplace(view.repo, app::DocumentEditor({view.repo, options_.actor, options_.document, options_.clock})).first->second;
}

std::string ServeHost::reviewRequest(const Request& r, std::string_view line)
{
    const auto view = useView(r);
    if (options_.actor.empty()) throw Failure{"not-offered", "schema", "this server was started for nobody: serve --as person/<name>"};
    const auto response = app::reviewRequest({view.repo, options_.document, options_.actor, false, options_.clock}, line);
    if (!response) throw Failure{"not-available", "", response.error()};
    return *response;
}

Instant ServeHost::now() const
{
    if (options_.clock) return options_.clock();
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string ServeHost::presenceRequest(const Request& r)
{
    const auto view = useView(r);
    if (options_.actor.empty()) throw Failure{"not-offered", "op", "this server was started for nobody: serve --as person/<name>"};
    const std::string& path = r.edit.path;
    if (!path.empty() && !BrowseSession::validPath(path)) throw Failure{"bad-request", "path", "a file path from the repository's root"};
    PresenceTable& table = presence_[view.repo];
    const Instant at = now();
    json::Writer w;
    envelope::open(w, kSessionSchema, r);
    if (r.op == "presence") {
        constexpr std::int64_t kLast = 1 << 30;
        if (r.from < 0 || r.from > kLast || r.to < 0 || r.to > kLast || (r.to != 0 && (r.from == 0 || r.to < r.from)))
            throw Failure{"bad-request", "from", "lines from 1, or neither for the whole file"};
        if (path.empty()) table.withdraw(r.session);
        else w.kv("expires", static_cast<std::int64_t>(table.put(r.session, {{{}, options_.actor}, path, static_cast<int>(r.from), static_cast<int>(r.to)}, r.ttl, at)));
    } else {
        auto reader = claims_.find(view.repo);
        if (reader == claims_.end())
            reader = claims_.emplace(view.repo, app::ClaimReader({view.repo, options_.document, options_.actor, false, options_.clock})).first;
        const auto claims = reader->second.live(at);
        if (!claims) w.kv("claimsProblem", claims.error());   // the sessions of this server are still known
        w.key("peers").beginArray();
        for (const PresenceEntry& entry : table.others(r.session, at)) {
            if (!path.empty() && entry.path != path) continue;
            w.beginObject().kv("actor", entry.actor.writer).kv("source", "presence").kv("path", entry.path);
            if (entry.from != 0) w.kv("from", entry.from).kv("to", entry.to == 0 ? entry.from : entry.to);
            w.kv("expires", static_cast<std::int64_t>(entry.expires)).endObject();
        }
        for (const Claim& claim : claims ? *claims : std::vector<Claim>{}) {
            const std::string in = claim.kind == TargetKind::file ? claim.target : claim.kind == TargetKind::region
                ? claim.target.substr(0, claim.target.find('#')) : claim.path;
            if (claim.holder.writer == options_.actor || (!path.empty() && in != path)) continue;
            w.beginObject().kv("actor", claim.holder.writer).kv("source", "claim").kv("kind", targetKindName(claim.kind)).kv("target", claim.target);
            if (!in.empty()) w.kv("path", in);
            w.kv("mode", claim.mode).kv("expires", static_cast<std::int64_t>(claim.expires)).endObject();
        }
        w.endArray();
    }
    envelope::close(w, r, true);
    return w.take();
}

std::string ServeHost::commandRequest(Request& r, std::string_view line)
{
    const CommandSpec& edit = app::documentEditCommand();
    json::Writer w;
    const auto finish = [&] {
        envelope::close(w, r, true);
        return w.take();
    };
    if (r.op == "commands") {
        useSession(r);
        envelope::open(w, kSessionSchema, r);
        w.key("commands").beginArray().beginObject().kv("id", edit.id).kv("schema", edit.schema).kv("op", edit.op).kv("class", commandClassName(edit.klass));
        w.key("confirm").beginObject().kv("title", edit.title).key("show").beginArray();
        for (const std::string& member : edit.show) w.str(member);
        w.endArray().endObject().kvBool("available", !options_.actor.empty()).endObject().endArray();
        return finish();
    }
    const auto view = useView(r);
    if (options_.actor.empty()) throw Failure{"not-offered", "op", "this server was started for nobody: serve --as person/<name>"};
    if (!view.worktree) throw Failure{"not-editable", "view", "a commit cannot be changed: open the worktree"};
    app::DocumentEditor& editing = editor(view);
    const auto refused = [](const CommandRefusal& refusal) { return Failure{refusal.code, refusal.field, refusal.message}; };

    if (r.op == "prepare") {
        if (r.command != edit.id) throw Failure{"not-offered", "command", std::format("one of {}", edit.id)};
        if (r.request.empty()) throw Failure{"bad-request", "request", "required: the request the confirmation is for"};
        const std::string digest = envelope::requestDigest(r.request, kAsking);
        const auto confirmation = editing.prepare(gate_, editing.bound(r.session, r.requestId, digest));
        if (!confirmation) throw refused(confirmation.error());
        envelope::open(w, kSessionSchema, r);
        w.kv("confirmation", confirmation->name).kv("expires", static_cast<std::int64_t>(confirmation->expires));
        w.key("summary").beginObject().kv("title", edit.title).key("show").beginObject();
        json::withObject(r.request, [&](simdjson::ondemand::object& object) {
            for (auto field : object) {
                const std::string name(json::keyOf(field));
                if (std::ranges::find(edit.show, name) != edit.show.end()) w.kvRaw(name, std::string_view(field.value().raw_json()));
            }
        });
        w.endObject().endObject();
        return finish();
    }

    const std::string digest = envelope::requestDigest(line, kAsking);
    const auto done = editing.edit(gate_, editing.bound(r.session, r.requestId, digest), r.confirmation, r.edit);
    if (!done) throw refused(done.error());
    envelope::open(w, kSessionSchema, r);
    if (!done->head.empty()) w.key("at").beginObject().kv("revisionId", done->head).kvBool("worktree", true).endObject();
    json::withObject(done->result, [&](simdjson::ondemand::object& object) {
        for (auto field : object) {
            const std::string name(json::keyOf(field));
            w.kvRaw(name, std::string_view(field.value().raw_json()));
        }
    });
    if (done->replayed) w.kvBool("replayed", true);
    if (!done->written) w.kvBool("written", false);
    if (!done->recovered.empty()) {
        w.key("recovered").beginArray();
        for (const std::string& path : done->recovered) w.str(path);
        w.endArray();
    }
    return finish();
}

std::string ServeHost::sessionRequest(Request& r, std::string_view line)
{
    json::Writer w;
    const auto finish = [&] {
        envelope::close(w, r, true);
        return w.take();
    };

    if (r.op == "open") {
        const std::string id = "s" + std::to_string(nextSession_++);
        // The least recently used is taken from the table as it is chosen, so that no question can make it the newest in between.
        for (;;) {
            std::string oldest;
            {
                const std::scoped_lock lock(tables_);
                if (sessions_.size() < std::max<std::size_t>(1, options_.maxSessions)) {
                    sessions_.push_front(id);
                    break;
                }
                oldest = std::move(sessions_.back());
                sessions_.pop_back();
            }
            closeSession(oldest);
        }
        envelope::open(w, kSessionSchema, r);
        w.kv("session", id).key("repos").beginArray();
        for (const auto& [name, path] : options_.repos) w.str(name);
        w.endArray();
        return finish();
    }
    if (r.op == "close") {
        useSession(r);
        closeSession(r.session);
        envelope::open(w, kSessionSchema, r);
        return finish();
    }
    if (r.op == "view.open") {
        useSession(r);
        const auto repo = options_.repos.find(r.repo);
        if (repo == options_.repos.end()) throw Failure{"not-found", "repo", "not a repository this server was started with"};
        if (r.backend.empty()) r.backend = "cli";
        if (r.backend != "cli" && r.backend != "libgit2") throw Failure{"bad-request", "backend", "cli or libgit2"};
        if (r.pin.empty()) r.pin = "HEAD";
        auto opened = BrowseSession::open(repo->second, r.pin, r.backend == "libgit2" ? GitAccess::libgit2 : GitAccess::cli);
        if (!opened) throw Failure{"not-available", "pin", "repository, revision or selected Git backend unavailable"};
        const std::string revision(opened->revision());
        View view{"v" + std::to_string(nextView_++), r.session, repo->second, r.pin == kWorktreeRevision,
                  std::make_shared<BrowseQuery>(std::move(*opened), r.backend)};
        const std::string id = view.id, hello = view.query->hello();   // before any other lane can reach it
        std::list<View> crowded;
        {
            const std::scoped_lock lock(tables_);
            while (views_.size() >= std::max<std::size_t>(1, options_.maxViews)) crowded.splice(crowded.end(), views_, std::prev(views_.end()));
            views_.push_front(std::move(view));
        }
        crowded.clear();
        envelope::open(w, kSessionSchema, r);
        w.key("at").beginObject().kv("revisionId", revision);
        if (r.pin == kWorktreeRevision) w.kvBool("worktree", true);
        w.endObject();
        w.kv("view", id).kvRaw("info", hello);
        return finish();
    }
    if (r.op == "view.close") {
        const std::string closing = useView(r).id;
        std::list<View> closed;
        {
            const std::scoped_lock lock(tables_);
            closed = takeViews([&](const View& v) { return v.id == closing; });
        }
        closed.clear();
        envelope::open(w, kSessionSchema, r);
        return finish();
    }
    if (r.op == "commands" || r.op == "prepare" || r.op == "edit") return commandRequest(r, line);
    if (r.op == "presence" || r.op == "peers") return presenceRequest(r);
    if (r.op == "fold") {
        if (r.request.empty()) throw Failure{"bad-request", "request", "required: the folding request"};
        // With a view the repository is the tree; without one the request carries its documents.
        auto folded = r.view.empty() ? foldToolJson(r.request) : useView(r).query->fold(r.request);
        if (!folded) throw Failure{"bad-request", "request", folded.error()};
        envelope::open(w, kSessionSchema, r);
        w.kvRaw("result", *folded);
        return finish();
    }
    throw Failure{r.op.empty() ? "bad-request" : "unknown-op", "op", std::format("one of {}", kSessionOps)};
}

}  // namespace sub0canvas::io
