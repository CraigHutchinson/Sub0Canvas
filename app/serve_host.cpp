#include "serve_host.hpp"

#include "envelope.hpp"
#include "fold_tool.hpp"

#include <algorithm>
#include <format>

namespace sub0canvas::io {
namespace {

using envelope::Failure;

constexpr std::string_view kSessionOps = "open, close, view.open, view.close, fold";

}  // namespace

struct ServeHost::Request : envelope::Common
{
    std::string session, view, repo, pin, backend, fold;
};

std::string ServeHost::handle(std::string_view line)
{
    Request r;
    std::string schema;
    // A refusal is an answer in the caller's protocol, echoing its op and id.
    const auto refuse = [&](const Failure& f) {
        return envelope::errorResponse(schema == kQuerySchema ? kQuerySchema : kSessionSchema, r.op, r.idJson, f);
    };
    if (line.size() > options_.maxRequestBytes) return refuse({"too-large", "", "request over maxRequestBytes"});
    try {
        json::withObject(line, [&](simdjson::ondemand::object& object) {
            for (auto field : object)
                if (json::keyOf(field) == "schema") schema = envelope::stringValue(field.value(), "schema");
        });
        if (schema != kSessionSchema && schema != kQuerySchema)
            return refuse({schema.empty() ? "bad-request" : "unsupported-schema", "schema",
                           std::format("one of {}, {}", kSessionSchema, kQuerySchema)});
        const bool query = schema == kQuerySchema;
        envelope::parse(line, schema, r, [&](const std::string& key, simdjson::ondemand::value v) {
            if (key == "session") r.session = envelope::stringValue(v, key);
            else if (key == "view") r.view = envelope::stringValue(v, key);
            else if (query) return true;   // the view's own members: its `handle` reads them
            else if (key == "repo") r.repo = envelope::stringValue(v, key);
            else if (key == "pin") r.pin = envelope::stringValue(v, key);
            else if (key == "backend") r.backend = envelope::stringValue(v, key);
            else if (key == "request") r.fold = std::string(std::string_view(v.raw_json()));
            else return false;
            return true;
        });
        return query ? useView(r)->query->handle(line) : sessionRequest(r);
    } catch (const Failure& f) {
        return refuse(f);
    } catch (const simdjson::simdjson_error& e) {
        return refuse({"bad-request", "", std::string{"not a JSON object: "} + simdjson::error_message(e.error())});
    }
}

void ServeHost::useSession(const Request& request)
{
    const auto at = std::ranges::find(sessions_, request.session);
    if (at == sessions_.end()) throw Failure{"not-found", "session", "no such session: open one"};
    sessions_.splice(sessions_.begin(), sessions_, at);
}

std::list<ServeHost::View>::iterator ServeHost::useView(const Request& request)
{
    useSession(request);
    const auto at = std::ranges::find(views_, request.view, &View::id);
    if (at == views_.end() || at->session != request.session) throw Failure{"not-found", "view", "no such view in this session: open one"};
    views_.splice(views_.begin(), views_, at);
    return views_.begin();
}

void ServeHost::closeSession(const std::string& id)
{
    views_.remove_if([&](const View& v) { return v.session == id; });
    sessions_.remove(id);
}

std::string ServeHost::sessionRequest(Request& r)
{
    json::Writer w;
    const auto finish = [&] {
        envelope::close(w, r, true);
        return w.take();
    };

    if (r.op == "open") {
        const std::string id = "s" + std::to_string(nextSession_++);
        while (sessions_.size() >= std::max<std::size_t>(1, options_.maxSessions)) closeSession(std::string(sessions_.back()));
        sessions_.push_front(id);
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
        if (r.pin == "worktree") throw Failure{"not-available", "pin", "the worktree source is not served yet"};
        auto opened = BrowseSession::open(repo->second, r.pin, r.backend == "libgit2" ? GitAccess::libgit2 : GitAccess::cli);
        if (!opened) throw Failure{"not-available", "pin", "repository, revision or selected Git backend unavailable"};
        const std::string revision(opened->revision());
        View view{"v" + std::to_string(nextView_++), r.session, std::make_unique<BrowseQuery>(std::move(*opened), r.backend)};
        while (views_.size() >= std::max<std::size_t>(1, options_.maxViews)) views_.pop_back();
        views_.push_front(std::move(view));
        envelope::open(w, kSessionSchema, r);
        w.key("at").beginObject().kv("revisionId", revision).endObject();
        w.kv("view", views_.front().id).kvRaw("info", views_.front().query->hello());
        return finish();
    }
    if (r.op == "view.close") {
        views_.erase(useView(r));
        envelope::open(w, kSessionSchema, r);
        return finish();
    }
    if (r.op == "fold") {
        if (r.fold.empty()) throw Failure{"bad-request", "request", "required: the folding request"};
        auto folded = foldToolJson(r.fold);
        if (!folded) throw Failure{"bad-request", "request", folded.error()};
        envelope::open(w, kSessionSchema, r);
        w.kvRaw("result", *folded);
        return finish();
    }
    throw Failure{r.op.empty() ? "bad-request" : "unknown-op", "op", std::format("one of {}", kSessionOps)};
}

}  // namespace sub0canvas::io
