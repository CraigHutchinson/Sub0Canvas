// The query layer (docs/QUERY.md): parse a request, answer one bounded page, write the response through the shared projection (projection.hpp).
#include "sub0canvas/query.hpp"

#include "envelope.hpp"
#include "json_util.hpp"
#include "projection.hpp"
#include "sub0canvas/activity.hpp"
#include "sub0canvas/content_id.hpp"
#include "tag_visibility.hpp"

#include <algorithm>
#include <charconv>
#include <optional>

namespace sub0canvas {

namespace {

using json::Writer;

std::int64_t num(std::size_t v) { return static_cast<std::int64_t>(v); }

using envelope::Failure;
using envelope::stringList;
using envelope::stringValue;

constexpr std::string_view kOps = "info, tree, coverage, file, revisions, blocks, layers, layer, backlinks, link-report, events, activity";
constexpr std::size_t kMaxFilterValues = 64;

// ---- the policy --------------------------------------------------------------------------------------------------------------------------------------------

std::string_view unknownName(UnknownFields u)
{
    return u == UnknownFields::ignore ? "ignore" : u == UnknownFields::echo ? "echo" : "reject";
}

std::size_t sizeOf(simdjson::ondemand::value v, const std::string& field)
{
    std::int64_t n = 0;
    if (v.get_int64().get(n) != simdjson::SUCCESS || n < 1) throw Failure{"bad-policy", field, "must be a whole number of at least 1"};
    return static_cast<std::size_t>(n);
}

}  // namespace

std::expected<QueryPolicy, std::string> parseQueryPolicy(std::string_view text)
{
    QueryPolicy p;
    try {
        json::withObject(text, [&](simdjson::ondemand::object& obj) {
            for (auto field : obj) {
                const std::string key{json::keyOf(field)};
                simdjson::ondemand::value v = field.value();
                auto page = [&](QueryPolicy::Page& pg) {
                    simdjson::ondemand::object o;
                    if (v.get_object().get(o) != simdjson::SUCCESS) throw Failure{"bad-policy", key, "must be an object {default, max}"};
                    for (auto f : o) {
                        const std::string k{json::keyOf(f)};
                        if (k == "default") pg.defaultItems = sizeOf(f.value(), key + ".default");
                        else if (k == "max") pg.maxItems = sizeOf(f.value(), key + ".max");
                        else throw Failure{"bad-policy", key + "." + k, "unknown member"};
                    }
                    if (pg.defaultItems > pg.maxItems) throw Failure{"bad-policy", key, "default is above max"};
                };
                if (key == "tree") page(p.tree);
                else if (key == "blocks") page(p.blocks);
                else if (key == "layers") page(p.layers);
                else if (key == "layer") page(p.layer);
                else if (key == "events") page(p.events);
                else if (key == "revisions") page(p.revisions);
                else if (key == "maxResponseBytes") p.maxResponseBytes = sizeOf(v, key);
                else if (key == "maxTextBytes") p.maxTextBytes = sizeOf(v, key);
                else if (key == "maxRequestBytes") p.maxRequestBytes = sizeOf(v, key);
                else if (key == "maxHave") p.maxHave = sizeOf(v, key);
                else if (key == "maxScan") p.maxScan = sizeOf(v, key);
                else if (key == "unknownFields") {
                    std::string_view s;
                    if (v.get_string().get(s) != simdjson::SUCCESS) throw Failure{"bad-policy", key, "must be a string"};
                    if (s == "ignore") p.unknownFields = UnknownFields::ignore;
                    else if (s == "echo") p.unknownFields = UnknownFields::echo;
                    else if (s == "reject") p.unknownFields = UnknownFields::reject;
                    else throw Failure{"bad-policy", key, "must be ignore, echo or reject"};
                } else if (key == "hiddenTagPrefixes") {
                    simdjson::ondemand::array arr;
                    if (v.get_array().get(arr) != simdjson::SUCCESS) throw Failure{"bad-policy", key, "must be an array of strings"};
                    p.hiddenTagPrefixes.clear();
                    for (auto item : arr) {
                        std::string_view s;
                        if (item.get_string().get(s) != simdjson::SUCCESS) throw Failure{"bad-policy", key, "must be an array of strings"};
                        p.hiddenTagPrefixes.emplace_back(s);
                    }
                } else throw Failure{"bad-policy", key, "unknown member"};
            }
        });
    } catch (const Failure& b) {
        return std::unexpected(b.field + ": " + b.message);
    } catch (const simdjson::simdjson_error& e) {
        return std::unexpected(std::string{"not a JSON object: "} + simdjson::error_message(e.error()));
    }
    return p;
}

std::string queryPolicyJson(const QueryPolicy& p)
{
    Writer w;
    w.beginObject();
    auto page = [&](const char* name, const QueryPolicy::Page& pg) { w.key(name).beginObject().kv("default", num(pg.defaultItems)).kv("max", num(pg.maxItems)).endObject(); };
    page("tree", p.tree);
    page("blocks", p.blocks);
    page("layers", p.layers);
    page("layer", p.layer);
    page("events", p.events);
    page("revisions", p.revisions);
    w.kv("maxResponseBytes", num(p.maxResponseBytes)).kv("maxTextBytes", num(p.maxTextBytes)).kv("maxRequestBytes", num(p.maxRequestBytes));
    w.kv("maxHave", num(p.maxHave)).kv("maxScan", num(p.maxScan)).kv("unknownFields", unknownName(p.unknownFields));
    w.key("hiddenTagPrefixes").beginArray();
    for (const std::string& s : p.hiddenTagPrefixes) w.str(s);
    w.endArray().endObject();
    return w.take();
}

// ---- the document ------------------------------------------------------------------------------------------------------------------------------------------

namespace {

/// The segments of `path`; nullopt when the path is non-empty and has an empty segment. The empty path has no segments (the root).
std::optional<std::vector<std::string_view>> segments(std::string_view path)
{
    std::vector<std::string_view> out;
    if (path.empty()) return out;
    for (std::size_t start = 0;;) {
        const std::size_t slash = path.find('/', start);
        const std::string_view seg = path.substr(start, slash == std::string_view::npos ? std::string_view::npos : slash - start);
        if (seg.empty()) return std::nullopt;
        out.push_back(seg);
        if (slash == std::string_view::npos) return out;
        start = slash + 1;
    }
}

}  // namespace

bool QueryDocument::addRevision(const std::string& path, int revision, std::string revisionId, const std::string& text)
{
    const auto segs = segments(path);
    if (!segs || segs->empty()) return false;
    Folder* folder = &root_;
    std::vector<Folder*> chain{folder};
    for (std::size_t i = 0; i + 1 < segs->size(); ++i) {
        auto it = folder->folders.find((*segs)[i]);
        if (it == folder->folders.end()) it = folder->folders.emplace(std::string{(*segs)[i]}, std::make_unique<Folder>()).first;
        folder = it->second.get();
        chain.push_back(folder);
    }
    auto file = folder->files.find(segs->back());
    const bool isNew = file == folder->files.end();
    if (!isNew && revision <= file->second.back().number) return false;
    FileRevision r;
    r.number = revision;
    r.id = revisionId.empty() ? "r" + std::to_string(revision) : std::move(revisionId);
    r.textId = contentId(text);
    r.bytes = text.size();
    r.lines = static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n')) + (!text.empty() && text.back() != '\n' ? 1 : 0);
    texts_.try_emplace(r.textId, text);
    if (isNew) {
        file = folder->files.emplace(std::string{segs->back()}, std::vector<FileRevision>{}).first;
        for (Folder* f : chain) ++f->filesBelow;
    }
    file->second.push_back(std::move(r));
    ++generation_;
    return true;
}

const Folder* QueryDocument::folder(std::string_view path, std::size_t& steps) const
{
    const auto segs = segments(path);
    if (!segs) return nullptr;
    const Folder* f = &root_;
    for (const std::string_view seg : *segs) {
        ++steps;
        const auto it = f->folders.find(seg);
        if (it == f->folders.end()) return nullptr;
        f = it->second.get();
    }
    return f;
}

const std::vector<FileRevision>* QueryDocument::revisions(std::string_view path, std::size_t& steps) const
{
    const auto segs = segments(path);
    if (!segs || segs->empty()) return nullptr;
    const Folder* f = &root_;
    for (std::size_t i = 0; i + 1 < segs->size(); ++i) {
        ++steps;
        const auto it = f->folders.find((*segs)[i]);
        if (it == f->folders.end()) return nullptr;
        f = it->second.get();
    }
    ++steps;
    const auto it = f->files.find(segs->back());
    return it == f->files.end() ? nullptr : &it->second;
}

const std::string* QueryDocument::text(std::string_view textId) const
{
    const auto it = texts_.find(textId);
    return it == texts_.end() ? nullptr : &it->second;
}

// ---- the request -------------------------------------------------------------------------------------------------------------------------------------------

namespace {

struct Filter
{
    std::vector<std::string> kinds, states, tags, sources;
    std::string text;
};

struct Request : envelope::Common
{
    std::string path, cursor, textId, layer, key, source = "index";
    std::optional<std::int64_t> limit, revision, offset, from, maxBytes;
    std::vector<std::string> have;
    std::optional<Frontier> frontier;
    Filter filter;
    ActivitySelector activity;
    bool count = false;
    bool health = false;
    bool hasPath = false;
};

void parseFilter(simdjson::ondemand::value v, Filter& f, std::vector<std::string>& unknown)
{
    simdjson::ondemand::object o;
    if (v.get_object().get(o) != simdjson::SUCCESS) throw Failure{"bad-request", "query", "must be an object"};
    for (auto field : o) {
        const std::string key{json::keyOf(field)};
        simdjson::ondemand::value fv = field.value();
        if (key == "kinds") f.kinds = stringList(fv, "query.kinds", kMaxFilterValues);
        else if (key == "states") f.states = stringList(fv, "query.states", kMaxFilterValues);
        else if (key == "tags") f.tags = stringList(fv, "query.tags", kMaxFilterValues);
        else if (key == "sources") f.sources = stringList(fv, "query.sources", kMaxFilterValues);
        else if (key == "text") f.text = stringValue(fv, "query.text");
        else unknown.push_back("query." + key);
    }
}

void parseActivitySelector(simdjson::ondemand::value value, ActivitySelector& selector, std::vector<std::string>& unknown)
{
    simdjson::ondemand::object object;
    if (value.get_object().get(object) != simdjson::SUCCESS) throw Failure{"bad-request", "selector", "must be an object"};
    for (auto member : object) {
        const std::string key{json::keyOf(member)};
        auto field = member.value().value();
        const auto text = [&] { return stringValue(field, "selector." + key); };
        if (key == "run") selector.run = text();
        else if (key == "writer") selector.writer = text();
        else if (key == "part") selector.part = text();
        else if (key == "section") selector.section = text();
        else if (key == "attempt") {
            selector.attempt = envelope::wholeValue(field, "selector.attempt");
            if (*selector.attempt == 0) throw Failure{"bad-request", "selector.attempt", "attempts start at one"};
        }
        else if (key == "role") selector.role = text();
        else if (key == "conversation") selector.conversation = text();
        else if (key == "session") selector.session = text();
        else if (key == "actor") selector.actor = text();
        else if (key == "document") selector.document = text();
        else if (key == "path") selector.path = text();
        else if (key == "blockId") selector.blockId = text();
        else if (key == "item") selector.item = text();
        else if (key == "verbs") {
            selector.verbs = stringList(field, "selector.verbs", kMaxFilterValues);
            if (!std::ranges::all_of(selector.verbs, validActivityVerb))
                throw Failure{"bad-request", "selector.verbs", "give supported activity verbs"};
        } else unknown.push_back("selector." + key);
    }
}

/// Parses `text` into a request. The errors it throws are `Failure`s; a malformed document is a `simdjson_error`.
Request parseRequest(std::string_view text)
{
    Request r;
    envelope::parse(text, kQuerySchema, r, [&](const std::string& key, simdjson::ondemand::value v) {
        auto whole = [&] { return envelope::wholeValue(v, key); };
        if (key == "path") { r.path = stringValue(v, key); r.hasPath = true; }
        else if (key == "cursor") r.cursor = stringValue(v, key);
        else if (key == "limit") r.limit = whole();
        else if (key == "revision") r.revision = whole();
        else if (key == "offset") r.offset = whole();
        else if (key == "from") r.from = whole();
        else if (key == "frontier") {
            auto frontier = Frontier::fromJson(v.raw_json());
            if (!frontier) throw Failure{"bad-request", key, frontier.error()};
            r.frontier = std::move(*frontier);
        }
        else if (key == "maxBytes") r.maxBytes = whole();
        else if (key == "textId") r.textId = stringValue(v, key);
        else if (key == "layer") r.layer = stringValue(v, key);
        else if (key == "key") r.key = stringValue(v, key);
        else if (key == "source") r.source = stringValue(v, key);
        else if (key == "have") r.have = stringList(v, key, std::size_t{1} << 20);
        else if (key == "count") r.count = envelope::boolValue(v, key);
        else if (key == "health") r.health = envelope::boolValue(v, key);
        else if (key == "query") parseFilter(v, r.filter, r.unknown);
        else if (key == "selector") parseActivitySelector(v, r.activity, r.unknown);
        else return false;
        return true;
    });
    return r;
}

// ---- answering ---------------------------------------------------------------------------------------------------------------------------------------------

/// Everything a handler needs, and where it writes.
struct Ctx
{
    const QueryDocument& doc;
    const QueryPolicy& policy;
    const Request& req;
    QueryStats& stats;
    Writer w;
};

/// The position the answer was computed at: the document's generation, the index's event count and the store's head and event count (those that are attached).
void writeAt(Ctx& c)
{
    c.w.key("at").beginObject().kv("generation", num(c.doc.generation()));
    if (c.doc.index() != nullptr) c.w.kv("indexEvents", num(c.doc.index()->events().size()));
    if (c.doc.store() != nullptr) c.w.kv("storeHead", static_cast<std::int64_t>(c.doc.store()->head())).kv("storeEvents", static_cast<std::int64_t>(c.doc.store()->eventCount()));
    c.w.endObject();
}

void begin(Ctx& c)
{
    envelope::open(c.w, kQuerySchema, c.req);
    writeAt(c);
}

void finish(Ctx& c) { envelope::close(c.w, c.req, c.policy.unknownFields == UnknownFields::echo); }

/// The page size of a request: its `limit` clamped to the policy's maximum (the response says it was), the policy's default when none is named.
std::size_t pageSize(Ctx& c, const QueryPolicy::Page& page) { return envelope::pageLimit(c.w, c.req.limit, page.defaultItems, page.maxItems); }

bool full(Ctx& c) { return c.w.view().size() >= c.policy.maxResponseBytes; }

void nextCursor(Ctx& c, const std::optional<std::string>& cursor) { envelope::next(c.w, cursor); }

std::size_t cursorNumber(const std::string& cursor) { return envelope::tokenNumber(cursor); }

const std::string& needPath(const Ctx& c)
{
    if (!c.req.hasPath) throw Failure{"bad-request", "path", "required"};
    return c.req.path;
}

// ---- info ---------------------------------------------------------------------------------------------------------------------------------------------------

void opInfo(Ctx& c)
{
    begin(c);
    c.w.key("ops").beginArray();
    for (const char* op : {"info", "tree", "coverage", "file", "revisions", "blocks", "layers", "layer", "backlinks", "link-report", "events", "activity"}) c.w.str(op);
    c.w.endArray().kvRaw("policy", queryPolicyJson(c.policy)).kv("files", num(c.doc.fileCount()));
    c.w.kvBool("index", c.doc.index() != nullptr).kvBool("store", c.doc.store() != nullptr);
    if (const Store* store = c.doc.store()) {
        c.w.kv("layerCount", num(store->state().layers.size())).kvRaw("storeFrontier", store->frontier().toJson());
    }
    c.stats.visited += 1;
    finish(c);
}

// ---- tree ---------------------------------------------------------------------------------------------------------------------------------------------------

const Folder& needFolder(Ctx& c)
{
    std::size_t steps = 0;
    const Folder* folder = c.doc.folder(c.req.path, steps);
    c.stats.visited += steps;
    if (folder == nullptr) {
        std::size_t s2 = 0;
        if (c.doc.revisions(c.req.path, s2) != nullptr) throw Failure{"not-a-folder", "path", c.req.path + " is a file"};
        throw Failure{"not-found", "path", "no folder " + c.req.path};
    }
    return *folder;
}

void opTree(Ctx& c)
{
    const Folder* folder = &needFolder(c);
    begin(c);
    c.w.kv("path", c.req.path).kv("folders", num(folder->folders.size())).kv("files", num(folder->files.size())).kv("filesBelow", num(folder->filesBelow));
    const std::size_t limit = pageSize(c, c.policy.tree);

    // The children are the folders (by name) then the files (by name); a cursor is the last name sent, so a page costs its entries, not its offset.
    auto fit = folder->folders.begin();
    auto lit = folder->files.begin();
    if (!c.req.cursor.empty()) {
        const std::string_view cur = c.req.cursor;
        if (cur.size() < 2 || cur[1] != ':' || (cur[0] != 'd' && cur[0] != 'f')) throw Failure{"bad-cursor", "cursor", "not a cursor this server issued"};
        const std::string name{cur.substr(2)};
        if (cur[0] == 'd') fit = folder->folders.upper_bound(name);
        else { fit = folder->folders.end(); lit = folder->files.upper_bound(name); }
    }
    c.w.key("entries").beginArray();
    std::size_t sent = 0;
    std::optional<std::string> next;
    std::string last;
    while ((fit != folder->folders.end() || lit != folder->files.end())) {
        if (sent >= limit || (sent > 0 && full(c))) { next = last; break; }
        if (fit != folder->folders.end()) {
            const Folder& f = *fit->second;
            c.w.beginObject().kv("name", fit->first).kv("kind", "folder").kv("folders", num(f.folders.size())).kv("files", num(f.files.size())).kv("filesBelow", num(f.filesBelow)).endObject();
            last = "d:" + fit->first;
            ++fit;
        } else {
            const FileRevision& r = lit->second.back();
            c.w.beginObject().kv("name", lit->first).kv("kind", "file");
            projection::writeFileRef(c.w, r.number, r.id, r.textId);
            c.w.kv("bytes", num(r.bytes)).kv("lines", num(r.lines));
            if (const BlockIndex* index = c.doc.index()) {
                const auto outliner = index->outlinerOf(c.req.path.empty() ? lit->first : c.req.path + "/" + lit->first);
                if (outliner && outliner->support != OutlineSupport::tree) c.w.kv("support", supportName(outliner->support));
            }
            c.w.endObject();
            last = "f:" + lit->first;
            ++lit;
        }
        ++sent;
    }
    c.w.endArray();
    nextCursor(c, next);
    c.stats.visited += sent;
    c.stats.entries = sent;
    finish(c);
}

// ---- coverage ------------------------------------------------------------------------------------------------------------------------------------------------

/// The walk of one page: the folders of a folder (by name) before its files (by name), at most `left` files, resuming after the path `after`.
struct CoverageWalk
{
    const BlockIndex& index;
    std::size_t left, files = 0;
    Coverage rows;
    std::string last;           ///< the last file counted, relative to the folder asked for
    bool more = false;

    void walk(const Folder& folder, const std::string& full, const std::string& relative, std::string_view after)
    {
        const auto slash = after.find('/');
        auto fit = folder.folders.begin();
        auto lit = folder.files.begin();
        if (slash != std::string_view::npos) {
            const std::string name{after.substr(0, slash)};
            if (const auto inside = folder.folders.find(name); inside != folder.folders.end())
                walk(*inside->second, full + name + "/", relative + name + "/", after.substr(slash + 1));
            fit = folder.folders.upper_bound(name);
        } else if (!after.empty()) {
            fit = folder.folders.end();
            lit = folder.files.upper_bound(std::string{after});
        }
        for (; !more && fit != folder.folders.end(); ++fit) walk(*fit->second, full + fit->first + "/", relative + fit->first + "/", {});
        for (; !more && lit != folder.files.end(); ++lit) {
            if (left == 0) { more = true; return; }
            --left;
            ++files;
            last = relative + lit->first;
            if (const auto outliner = index.outlinerOf(full + lit->first)) countCoverage(rows, full + lit->first, *outliner);
        }
    }
};

void opCoverage(Ctx& c)
{
    if (c.doc.index() == nullptr) throw Failure{"not-available", "", "this document has no block index"};
    const Folder& folder = needFolder(c);
    CoverageWalk page{*c.doc.index(), c.policy.maxScan, 0, {}, {}, false};
    page.walk(folder, c.req.path.empty() ? std::string{} : c.req.path + "/", {}, c.req.cursor);
    begin(c);
    c.w.kv("path", c.req.path).kv("filesBelow", num(folder.filesBelow)).kv("scanned", num(page.files)).kvRaw("coverage", coverageJson(page.rows));
    nextCursor(c, page.more ? std::optional<std::string>{page.last} : std::nullopt);
    c.stats.visited += page.files;
    c.stats.entries = page.rows.size();
    finish(c);
}

// ---- file and revisions ---------------------------------------------------------------------------------------------------------------------------------------

bool validUtf8(std::string_view s) { return simdjson::validate_utf8(s.data(), s.size()); }

void opFile(Ctx& c)
{
    const bool byPath = c.req.hasPath, byId = !c.req.textId.empty();
    if (byPath == byId) throw Failure{"bad-request", byPath ? "textId" : "path", "give a path (with an optional revision) or a textId, not both and not neither"};
    if (c.req.have.size() > c.policy.maxHave) throw Failure{"bad-request", "have", "too many content ids (at most " + std::to_string(c.policy.maxHave) + ")"};
    const FileRevision* rev = nullptr;
    std::string textId = c.req.textId;
    if (byPath) {
        std::size_t steps = 0;
        const auto* revs = c.doc.revisions(c.req.path, steps);
        c.stats.visited += steps;
        if (revs == nullptr) throw Failure{"not-found", "path", "no file " + c.req.path};
        if (c.req.revision) {
            const auto it = std::find_if(revs->begin(), revs->end(), [&](const FileRevision& r) { return r.number == *c.req.revision; });
            if (it == revs->end()) throw Failure{"not-found", "revision", "no revision " + std::to_string(*c.req.revision) + " of " + c.req.path};
            rev = &*it;
        } else rev = &revs->back();
        textId = rev->textId;
    }
    const std::string* text = c.doc.text(textId);
    if (text == nullptr) throw Failure{"not-found", "textId", "no text with content id " + textId};
    c.stats.visited += 1;
    begin(c);
    if (byPath) {
        c.w.kv("path", c.req.path);
        projection::writeFileRef(c.w, rev->number, rev->id, rev->textId);
        c.w.kv("lines", num(rev->lines));
    } else c.w.kv("textId", textId);
    c.w.kv("bytes", num(text->size()));
    // R-AUTH-14: a text the client holds is not sent again.
    if (std::find(c.req.have.begin(), c.req.have.end(), textId) != c.req.have.end()) {
        c.w.kvBool("have", true);
        finish(c);
        return;
    }
    const std::size_t offset = c.req.offset ? static_cast<std::size_t>(*c.req.offset) : 0;
    if (offset > text->size()) throw Failure{"bad-request", "offset", "past the end of the text (" + std::to_string(text->size()) + " bytes)"};
    if (offset < text->size() && (static_cast<unsigned char>((*text)[offset]) & 0xC0) == 0x80) throw Failure{"bad-request", "offset", "splits a character: use a `next` this server issued"};
    std::size_t most = c.policy.maxTextBytes;
    if (c.req.maxBytes) most = std::min(most, std::max<std::size_t>(1, static_cast<std::size_t>(*c.req.maxBytes)));
    std::size_t end = std::min(text->size(), offset + most);
    while (end < text->size() && end > offset && (static_cast<unsigned char>((*text)[end]) & 0xC0) == 0x80) --end;   // never split a character
    if (end == offset) {   // one character longer than the bound: send it whole, so the reader always advances
        end = std::min(text->size(), offset + 1);
        while (end < text->size() && (static_cast<unsigned char>((*text)[end]) & 0xC0) == 0x80) ++end;
    }
    const std::string_view chunk = std::string_view{*text}.substr(offset, end - offset);
    c.w.kv("offset", num(offset)).kv("length", num(chunk.size()));
    if (validUtf8(chunk)) c.w.kv("text", chunk);
    else c.w.kvBool("binary", true);
    c.w.key("next");
    if (end < text->size()) c.w.num(num(end)); else c.w.null();
    c.stats.entries = 1;
    finish(c);
}

void opRevisions(Ctx& c)
{
    std::size_t steps = 0;
    const auto* revs = c.doc.revisions(needPath(c), steps);
    c.stats.visited += steps;
    if (revs == nullptr) throw Failure{"not-found", "path", "no file " + c.req.path};
    begin(c);
    c.w.kv("path", c.req.path).kv("total", num(revs->size()));
    const std::size_t limit = pageSize(c, c.policy.revisions);
    auto it = revs->begin();
    if (!c.req.cursor.empty()) {
        const std::size_t after = cursorNumber(c.req.cursor);
        it = std::upper_bound(revs->begin(), revs->end(), after, [](std::size_t n, const FileRevision& r) { return n < static_cast<std::size_t>(r.number); });
    }
    c.w.key("entries").beginArray();
    std::size_t sent = 0;
    std::optional<std::string> next;
    for (; it != revs->end(); ++it) {
        if (sent >= limit || (sent > 0 && full(c))) { next = std::to_string(std::prev(it)->number); break; }
        c.w.beginObject();
        projection::writeFileRef(c.w, it->number, it->id, it->textId);
        c.w.kv("bytes", num(it->bytes)).kv("lines", num(it->lines)).endObject();
        ++sent;
    }
    c.w.endArray();
    nextCursor(c, next);
    c.stats.visited += sent;
    c.stats.entries = sent;
    finish(c);
}

// ---- blocks -------------------------------------------------------------------------------------------------------------------------------------------------

void opBlocks(Ctx& c)
{
    const std::string& path = needPath(c);
    if (c.doc.index() == nullptr) throw Failure{"not-available", "", "this document has no block index"};
    const std::vector<const Block*> blocks = c.doc.index()->blocks(path);
    c.stats.visited += blocks.size();
    if (blocks.empty()) {
        std::size_t steps = 0;
        if (c.doc.revisions(path, steps) == nullptr) throw Failure{"not-found", "path", "no file " + path};
    }
    begin(c);
    c.w.kv("path", path).kv("total", num(blocks.size()));
    const std::size_t limit = pageSize(c, c.policy.blocks);
    std::size_t at = c.req.cursor.empty() ? 0 : cursorNumber(c.req.cursor);
    if (at > blocks.size()) throw Failure{"bad-cursor", "cursor", "past the end of the blocks"};
    c.w.key("entries").beginArray();
    std::size_t sent = 0;
    std::optional<std::string> next;
    for (; at < blocks.size(); ++at) {
        if (sent >= limit || (sent > 0 && full(c))) { next = std::to_string(at); break; }
        projection::writeBlock(c.w, *blocks[at]);
        ++sent;
    }
    c.w.endArray();
    nextCursor(c, next);
    c.stats.entries = sent;
    finish(c);
}

// ---- layers and one layer -----------------------------------------------------------------------------------------------------------------------------------

void opLayers(Ctx& c)
{
    if (c.doc.store() == nullptr) throw Failure{"not-available", "", "this document has no store"};
    const auto& layers = c.doc.store()->state().layers;
    begin(c);
    c.w.kv("total", num(layers.size()));
    const std::size_t limit = pageSize(c, c.policy.layers);
    auto it = layers.begin();
    if (!c.req.cursor.empty()) it = layers.upper_bound(c.req.cursor);
    c.w.key("entries").beginArray();
    std::size_t sent = 0;
    std::optional<std::string> next;
    for (; it != layers.end(); ++it) {
        if (sent >= limit || (sent > 0 && full(c))) { next = std::prev(it)->first; break; }
        c.w.beginObject().kv("name", it->first).kv("items", num(it->second.size()));
        if (const auto m = c.doc.layerMeta().find(it->first); m != c.doc.layerMeta().end())
            c.w.kv("label", m->second.label).kv("description", m->second.description).kv("producer", m->second.producer);
        c.w.endObject();
        ++sent;
    }
    c.w.endArray();
    nextCursor(c, next);
    c.stats.visited += sent;
    c.stats.entries = sent;
    finish(c);
}

bool inList(const std::vector<std::string>& list, std::string_view v) { return list.empty() || std::find(list.begin(), list.end(), v) != list.end(); }

/// The store's own rule (`Store::items`, A11), restated over the request's lists so that a layer page costs its scan and not a pass over the whole layer; the test
/// `layer filters agree with Store::items` keeps the two the same.
bool matches(const StoredItem& it, const Filter& q, const std::vector<std::string>& hidden)
{
    if (!inList(q.kinds, it.item.kind) || !inList(q.states, stateName(it.state)) || !inList(q.sources, it.source)) return false;
    if (!q.tags.empty() && std::none_of(it.tags.begin(), it.tags.end(), [&](const std::string& t) { return inList(q.tags, t); })) return false;
    if (!q.text.empty() && it.item.title.find(q.text) == std::string::npos && it.item.detail.find(q.text) == std::string::npos) return false;
    for (const std::string& t : it.tags)
        if (hasHiddenTagPrefix(t, hidden) && std::find(q.tags.begin(), q.tags.end(), t) == q.tags.end()) return false;
    return true;
}

LinkHealthContext linkContext(const QueryDocument& doc)
{
    LinkHealthContext context;
    if (const BlockIndex* index = doc.index()) context.resolves = [index, &doc](const Anchor& a) {
        if (!a.blockId.empty()) return index->resolve(a.blockId) != nullptr;
        std::size_t steps = 0;
        return a.line > 0 && doc.revisions(a.path, steps) != nullptr;
    };
    return context;
}

void opLayer(Ctx& c)
{
    if (c.doc.store() == nullptr) throw Failure{"not-available", "", "this document has no store"};
    if (c.req.layer.empty()) throw Failure{"bad-request", "layer", "required"};
    const auto& layers = c.doc.store()->state().layers;
    const auto found = layers.find(c.req.layer);
    if (found == layers.end()) throw Failure{"not-found", "layer", "no layer " + c.req.layer};
    const std::vector<StoredItem*>& list = found->second;
    begin(c);
    c.w.kv("layer", c.req.layer).kv("total", num(list.size()));
    if (c.req.count) {   // an explicit full pass, itself bounded by the scan limit
        if (list.size() > c.policy.maxScan) c.w.key("matched").null();
        else {
            std::size_t n = 0;
            for (const StoredItem* it : list) n += matches(*it, c.req.filter, c.policy.hiddenTagPrefixes) ? 1 : 0;
            c.w.kv("matched", num(n));
            c.stats.visited += list.size();
        }
    }
    const std::size_t limit = pageSize(c, c.policy.layer);
    // The cursor is the layer number of the last item examined: numbers are places in the layer, so a page costs its scan, and new items (appended) and items
    // that change state between pages cannot make a page repeat or skip one.
    std::size_t at = c.req.cursor.empty() ? 0 : cursorNumber(c.req.cursor);
    if (at > list.size()) throw Failure{"bad-cursor", "cursor", "past the end of the layer"};
    c.w.key("entries").beginArray();
    std::size_t sent = 0, scanned = 0;
    std::optional<std::string> next;
    const auto context = linkContext(c.doc);
    for (; at < list.size(); ++at) {
        if (sent >= limit || scanned >= c.policy.maxScan || (sent > 0 && full(c))) { next = std::to_string(at); break; }
        ++scanned;
        const StoredItem& it = *list[at];
        if (!matches(it, c.req.filter, c.policy.hiddenTagPrefixes)) continue;
        c.w.beginObject();
        projection::writeStoredLayerItemMembers(c.w, *c.doc.store(), it, static_cast<int>(at + 1), c.policy.hiddenTagPrefixes, nullptr, &context);
        c.w.endObject();
        ++sent;
    }
    c.w.endArray();
    c.w.kv("scanned", num(scanned));
    nextCursor(c, next);
    c.stats.visited += scanned;
    c.stats.entries = sent;
    finish(c);
}

void opBacklinks(Ctx& c)
{
    const Store* store = c.doc.store();
    if (!store) throw Failure{"not-available", "", "this document has no store"};
    if (c.req.key.empty()) throw Failure{"bad-request", "key", "required"};
    if (!store->item(c.req.key) || hiddenStoreItem(*store, c.policy.hiddenTagPrefixes, c.req.key))
        throw Failure{"not-found", "key", "no visible item with this key"};
    const auto found = store->state().backlinks.find(c.req.key);
    const std::span<const Backlink> links = found == store->state().backlinks.end()
        ? std::span<const Backlink>{} : std::span<const Backlink>{found->second};
    std::size_t at = c.req.cursor.empty() ? 0 : cursorNumber(c.req.cursor);
    if (at > links.size()) throw Failure{"bad-cursor", "cursor", "past the end of the backlink list"};
    begin(c);
    c.w.kv("key", c.req.key);
    const std::size_t limit = pageSize(c, c.policy.layer);
    c.w.key("entries").beginArray();
    std::size_t sent = 0, scanned = 0;
    const auto context = c.req.health ? linkContext(c.doc) : LinkHealthContext{};
    std::map<std::pair<std::string_view, std::string_view>, LinkHealth> assessments;
    for (; at < links.size() && sent < limit && scanned < c.policy.maxScan && !(sent > 0 && full(c)); ++at, ++scanned) {
        const Backlink& link = links[at];
        if (hiddenStoreItem(*store, c.policy.hiddenTagPrefixes, link.fromKey)) continue;
        c.w.beginObject().kv("fromKey", link.fromKey).kv("kind", link.kind);
        if (c.req.health) {
            const StoredItem* source = store->item(link.fromKey);
            if (source) {
                const auto relation = std::ranges::find_if(source->links, [&](const Link& edge) { return edge.key == c.req.key && edge.kind == link.kind; });
                if (relation != source->links.end()) {
                    // Every row has the same target. Restatements sharing a receipt share its health at this cut.
                    const auto slot = static_cast<std::size_t>(relation - source->links.begin());
                    const auto seen = store->linkReceipt(*source, slot);
                    auto [known, added] = assessments.try_emplace({relation->kind, seen}, LinkHealth::unversioned);
                    if (added) known->second = store->linkHealth(*relation, seen, context);
                    c.w.kv("health", linkHealthName(known->second));
                }
            }
        }
        c.w.endObject();
        ++sent;
    }
    c.w.endArray().kv("scanned", num(scanned));
    nextCursor(c, at < links.size() ? std::optional{std::to_string(at)} : std::nullopt);
    c.stats.visited += scanned;
    c.stats.entries = sent;
    finish(c);
}

void opLinkReport(Ctx& c)
{
    const Store* store = c.doc.store();
    if (!store) throw Failure{"not-available", "", "this document has no store"};
    const auto& items = store->state().items;
    const auto& rules = store->linkPolicy().kinds;
    // A whole-document audit is explicit. Bound item, link and policy work before
    // allocating the report; clients can page backlinks of a single target instead.
    std::size_t remaining = c.policy.maxScan;
    if (items.size() > remaining || (!items.empty() && rules.size() > (remaining - items.size()) / items.size()))
        throw Failure{"too-large", "op", "link report exceeds maxScan; read backlinks by target"};
    remaining -= items.size() * (1 + rules.size());
    for (const auto& [key, item] : items) {
        if (item.links.size() > remaining) throw Failure{"too-large", "op", "link report exceeds maxScan; read backlinks by target"};
        remaining -= item.links.size();
    }
    Query selection;
    selection.hiddenTagPrefixes = c.policy.hiddenTagPrefixes;
    const auto report = store->auditLinks(selection, linkContext(c.doc));
    std::size_t at = c.req.cursor.empty() ? 0 : cursorNumber(c.req.cursor);
    if (at > report.size()) throw Failure{"bad-cursor", "cursor", "past the end of the report"};
    begin(c);
    c.w.kv("total", num(report.size()));
    const std::size_t limit = pageSize(c, c.policy.layer);
    c.w.key("entries").beginArray();
    std::size_t sent = 0;
    for (; at < report.size() && sent < limit && !(sent > 0 && full(c)); ++at, ++sent) {
        const auto& issue = report[at];
        c.w.beginObject().kv("fromKey", issue.fromKey).kv("kind", issue.kind).kv("issue", linkIssueName(issue.issue));
        if (!issue.targetKey.empty()) c.w.kv("targetKey", issue.targetKey);
        c.w.endObject();
    }
    c.w.endArray();
    nextCursor(c, at < report.size() ? std::optional{std::to_string(at)} : std::nullopt);
    c.stats.visited += c.policy.maxScan - remaining;
    c.stats.entries = sent;
    finish(c);
}

// ---- events -------------------------------------------------------------------------------------------------------------------------------------------------

void opActivity(Ctx& c)
{
    const Store* store = c.doc.store();
    if (!store) throw Failure{"not-available", "", "this document has no store"};
    if (store->eventCount() != store->events().size())
        throw Failure{"gone", "", "activity history is not fully retained"};
    begin(c);
    const std::size_t limit = pageSize(c, c.policy.events);
    const auto projection = latestActivity(store->events(), c.req.activity, c.policy.maxScan, limit,
        [&](const Event& event, const ActivityTouch& touch) { return visibleActivity(*store, c.policy.hiddenTagPrefixes, event, touch); });
    c.w.key("entries").beginArray();
    std::size_t sent = 0;
    std::vector<std::string> ids;
    std::size_t identityBytes = 0;
    for (const Event* event : projection.latest) {
        // The identity strings are emitted after the entries, but count toward the same budget.
        if (sent != 0 && c.w.view().size() + identityBytes >= c.policy.maxResponseBytes) break;
        const auto encoded = eventJson(*event);
        ids.push_back(contentId(encoded));
        identityBytes += ids.back().size() + 3;
        c.w.raw(encoded);
        ++sent;
    }
    c.w.endArray().key("touchIds").beginArray();
    for (const auto& id : ids) c.w.strPlain(id);
    c.w.endArray().kv("scanned", num(projection.scanned)).kvBool("truncated", projection.truncated || sent < projection.latest.size());
    c.stats.visited = projection.scanned;
    c.stats.entries = sent;
    finish(c);
}

/// Store events are delivered against the current projection, including tags restored from a checkpoint.
bool visibleStoreEvent(const Store& store, const Event& event, const QueryPolicy& policy)
{
    const auto& prefixes = policy.hiddenTagPrefixes;
    if (prefixes.empty()) return true;
    if (event.kind == kActivityTouch) {
        const auto touch = readActivityTouch(event);
        return touch && visibleActivity(store, prefixes, event, *touch);
    }
    const auto hiddenItem = [&](std::string_view key) { return hiddenStoreItem(store, policy.hiddenTagPrefixes, key); };
    if (hiddenItem(event.subject)) return false;

    const bool tag = event.kind == "item.tag@1" || event.kind == "item.untag@1";
    const bool link = event.kind == "item.link@1" || event.kind == "item.link@2" || event.kind == "item.unlink@1";
    if (!tag && !link) return true;

    // These core envelopes can name a hidden tag or item beyond their subject.
    bool found = false, hidden = false;
    try {
        json::withObject(event.payload, [&](simdjson::ondemand::object& obj) {
            for (auto field : obj) {
                if (json::keyOf(field) != (tag ? "tag" : "key")) continue;
                const std::string_view value = field.value().get_string();
                found = true;
                hidden |= tag ? hasHiddenTagPrefix(value, prefixes) : hiddenItem(value);
            }
        });
    } catch (const simdjson::simdjson_error&) {
        return false;
    }
    return found && !hidden;
}

void opStoreEvents(Ctx& c)
{
    if (c.req.from) throw Failure{"bad-request", "from", "store events resume by frontier"};
    const Store* store = c.doc.store();
    if (!store) throw Failure{"not-available", "source", "this document has no store"};

    const Frontier empty;
    const Frontier& from = c.req.frontier ? *c.req.frontier : empty;
    const auto first = store->firstUnseenEvent(from);
    if (!first) throw Failure{"gone", "frontier", "unseen events are no longer held; read a snapshot and resume from its frontier"};
    const auto& events = store->events();
    std::uint64_t highestSeen = 0;
    for (const auto& writer : from.writers()) highestSeen = std::max(highestSeen, writer.second);
    // Bind an opaque page token to this cut, the requested frontier and the visibility policy.
    const auto cut = [&] {
        Writer w;
        w.beginArray().num(static_cast<std::int64_t>(store->eventCount())).num(static_cast<std::int64_t>(store->restoreGeneration()))
            .num(num(events.size())).raw(from.toJson()).raw(store->frontier().toJson()).beginArray();
        for (const auto& prefix : c.policy.hiddenTagPrefixes) w.str(prefix);
        w.endArray().endArray();
        return contentId(w.view());
    };
    std::string pageCut;
    std::size_t pos = *first;
    if (!c.req.cursor.empty()) {
        pageCut = cut();
        pos = envelope::pageOffset(c.req.cursor, pageCut);
        if (pos <= *first || pos >= events.size()) throw Failure{"bad-cursor", "cursor", "outside the event page range"};
    }

    begin(c);
    c.w.kv("source", c.req.source);
    const std::size_t limit = pageSize(c, c.policy.events);
    c.w.key("entries").beginArray();
    std::size_t sent = 0, scanned = 0;
    for (; pos < events.size(); ++pos) {
        if (sent >= limit || scanned >= c.policy.maxScan || (sent > 0 && full(c))) break;
        ++scanned;
        const Event& event = events[pos];
        if ((event.lamport <= highestSeen && from.covers(event)) || !visibleStoreEvent(*store, event, c.policy)) continue;
        c.w.raw(eventJson(event));
        ++sent;
    }
    c.w.endArray();
    if (pos < events.size()) nextCursor(c, envelope::pageToken(pos, pageCut.empty() ? cut() : pageCut));
    else {
        nextCursor(c, std::nullopt);
        c.w.kvRaw("frontier", store->frontier().toJson());
    }
    c.stats.visited += scanned;
    c.stats.entries = sent;
    finish(c);
}

void opEvents(Ctx& c)
{
    if (c.req.source == "store") return opStoreEvents(c);
    if (c.req.source != "index") throw Failure{"bad-request", "source", "must be index or store"};
    if (c.req.frontier) throw Failure{"bad-request", "frontier", "index events use from"};
    if (c.doc.index() == nullptr) throw Failure{"not-available", "source", "this document has no index"};
    const std::size_t end = c.doc.index()->events().size();
    const auto from = c.req.from ? static_cast<std::uint64_t>(*c.req.from) : 0;
    if (from > end) throw Failure{"bad-request", "from", "past the end of the log (" + std::to_string(end) + " events)"};
    begin(c);
    c.w.kv("source", c.req.source).kv("from", static_cast<std::int64_t>(from)).kv("end", num(end));
    const std::size_t limit = pageSize(c, c.policy.events);
    c.w.key("entries").beginArray();
    std::size_t pos = static_cast<std::size_t>(from), sent = 0;
    for (; pos < end; ++pos, ++sent) {
        if (sent >= limit || (sent > 0 && full(c))) break;
        projection::writeIndexEvent(c.w, *c.doc.index(), pos);
    }
    c.w.endArray().kv("next", num(pos));
    c.stats.visited += sent;
    c.stats.entries = sent;
    finish(c);
}

}  // namespace

std::string QueryServer::handle(std::string_view requestText, QueryStats* stats) const
{
    QueryStats local;
    QueryStats& st = stats != nullptr ? *stats : local;
    st = {};
    auto out = [&](std::string response) {
        st.responseBytes = response.size();
        return response;
    };
    if (requestText.size() > policy_.maxRequestBytes)
        return out(envelope::errorResponse(kQuerySchema, {}, {}, {"too-large", "", "the request is " + std::to_string(requestText.size()) + " bytes; at most " + std::to_string(policy_.maxRequestBytes)}));
    Request req;
    try {
        req = parseRequest(requestText);
    } catch (const Failure& b) {
        return out(envelope::errorResponse(kQuerySchema, {}, {}, {b.code, b.field, b.message}));
    } catch (const simdjson::simdjson_error& e) {
        return out(envelope::errorResponse(kQuerySchema, {}, {}, {"bad-request", "", std::string{"not a JSON object: "} + simdjson::error_message(e.error())}));
    }
    if (req.op.empty()) return out(envelope::errorResponse(kQuerySchema, {}, req.idJson, {"bad-request", "op", "required; one of " + std::string{kOps}}));
    if (policy_.unknownFields == UnknownFields::reject && !req.unknown.empty())
        return out(envelope::errorResponse(kQuerySchema, req.op, req.idJson, {"unknown-field", req.unknown.front(), "this server does not know the member (policy: reject)"}));
    Ctx c{document_, policy_, req, st, {}};
    try {
        if (req.op == "info") opInfo(c);
        else if (req.op == "tree") opTree(c);
        else if (req.op == "coverage") opCoverage(c);
        else if (req.op == "file") opFile(c);
        else if (req.op == "revisions") opRevisions(c);
        else if (req.op == "blocks") opBlocks(c);
        else if (req.op == "layers") opLayers(c);
        else if (req.op == "layer") opLayer(c);
        else if (req.op == "backlinks") opBacklinks(c);
        else if (req.op == "link-report") opLinkReport(c);
        else if (req.op == "events") opEvents(c);
        else if (req.op == "activity") opActivity(c);
        else return out(envelope::errorResponse(kQuerySchema, req.op, req.idJson, {"unknown-op", "op", "one of " + std::string{kOps}}));
    } catch (const Failure& f) {
        st = {};
        return out(envelope::errorResponse(kQuerySchema, req.op, req.idJson, f));
    }
    return out(c.w.take());
}

}  // namespace sub0canvas
