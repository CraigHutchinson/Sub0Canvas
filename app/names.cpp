// sub0canvas declared and uses: what a revision's files declare, and where they write a name (R-BLK-13 and 14).
//
//   sub0canvas declared [--repo DIR] [--rev REV] [--json] [--] [PATHSPEC...]
//   sub0canvas uses NAME [--repo DIR] [--rev REV] [--json] [--] [PATHSPEC...]
#include <cstdint>
#include <sub0canvas/names.hpp>

#include "cli_util.hpp"
#include "git_source.hpp"
#include "json_util.hpp"

#include <print>
#include <string>
#include <utility>
#include <vector>

namespace sub0canvas::app {

namespace {

constexpr std::size_t kBatch = 256;   ///< files read from git at once

struct Request
{
    std::string repo = ".", revision = "HEAD", name;
    std::vector<std::string> pathspecs;
    bool json = false;
};

Request requestOf(int argc, char** argv, bool named)
{
    Request request;
    Args args(argc, argv, 2);
    while (const auto arg = args.next()) {
        const std::string& a = arg->text;
        if (named && request.name.empty() && arg->operand) request.name = a;
        else if (arg->operand) request.pathspecs.push_back(a);
        else if (a == "--repo") request.repo = orFail(args.value(a));
        else if (a == "--rev") request.revision = orFail(args.value(a));
        else if (a == "--json") request.json = true;
        else fail("unknown option " + a);
    }
    if (named && request.name.empty()) fail("name what to look for: sub0canvas uses NAME");
    orFail(requireValue("--repo", request.repo));
    orFail(requireRevision("--rev", request.revision));
    for (const auto& pathspec : request.pathspecs) orFail(requireValue("a pathspec", pathspec));
    return request;
}

/// Calls `visit(path, text)` for each text file of the request's revision, and returns how many files it has.
template<class Visit>
std::size_t eachFile(const Request& request, Visit visit)
{
    const GitSource source(request.repo);
    const auto commit = source.resolve(request.revision);
    if (!commit) fail("unknown revision " + request.revision);
    const auto listing = source.list(*commit, request.pathspecs);
    if (!listing.known) fail("could not list the files of " + request.revision);
    for (std::size_t from = 0; from < listing.paths.size(); from += kBatch) {
        std::vector<FileRef> refs;
        for (std::size_t i = from; i < listing.paths.size() && i < from + kBatch; ++i) refs.push_back({*commit, listing.paths[i]});
        const auto texts = source.read(refs);
        for (std::size_t i = 0; i < refs.size() && i < texts.size(); ++i)
            if (texts[i].presence != Presence::absent && !texts[i].text.contains('\0')) visit(refs[i].path, texts[i]);
    }
    return listing.paths.size();
}

}  // namespace

int declaredCommand(int argc, char** argv)
{
    const auto request = requestOf(argc, argv, false);
    json::Writer w;
    w.beginObject().key("declared").beginArray();
    eachFile(request, [&](const std::string& path, const FileText& file) {
        for (const auto& d : declarationsOf(path, file.text)) {
            if (request.json) {
                w.beginObject().kv("path", path).kv("kind", d.kind).kv("name", d.qualifiedName).kv("signature", d.signature);
                w.kv("line", d.nameLine).kv("first", d.first).kv("last", d.last);
                if (!d.summary.empty()) w.kv("summary", d.summary);
                w.endObject();
            } else {
                std::println("{}:{}  {}  {}  {}{}{}", path, d.nameLine, d.kind, d.qualifiedName, d.signature, d.summary.empty() ? "" : "  -- ", d.summary);
            }
        }
    });
    w.endArray().endObject();
    if (request.json) std::println("{}", w.take());
    return 0;
}

int usesCommand(int argc, char** argv)
{
    const auto request = requestOf(argc, argv, true);
    json::Writer w;
    w.beginObject().kv("name", request.name).key("uses").beginArray();
    std::size_t sites = 0, holding = 0;
    std::vector<std::pair<std::string, std::string>> unread;
    const auto files = eachFile(request, [&](const std::string& path, const FileText& file) {
        if (file.presence == Presence::unknown) {
            unread.emplace_back(path, "its text is not available");
            return;
        }
        auto found = usesOf(path, file.text, request.name);
        if (!found.unread.empty()) unread.emplace_back(path, std::move(found.unread));
        sites += found.sites.size();
        holding += !found.sites.empty();
        for (const auto& use : found.sites) {
            if (request.json) {
                w.beginObject().kv("path", path).kv("line", use.line).kv("column", use.column).kv("kind", useKindName(use.kind));
                if (!use.qualifier.empty()) w.kv("qualifier", use.qualifier);
                if (!use.within.empty()) w.kv("within", use.within);
                w.endObject();
            } else {
                std::println("{}:{}:{}  {}{}{}{}{}", path, use.line, use.column, useKindName(use.kind), use.qualifier.empty() ? "" : "  on ", use.qualifier,
                             use.within.empty() ? "" : "  in ", use.within);
            }
        }
    });
    w.endArray().key("files").num(static_cast<std::int64_t>(files)).key("unread").beginArray();
    for (const auto& [path, why] : unread) w.beginObject().kv("path", path).kv("why", why).endObject();
    w.endArray().endObject();
    if (request.json) {
        std::println("{}", w.take());
        return 0;
    }
    for (const auto& [path, why] : unread) std::println("not read reliably: {}  ({})", path, why);
    std::println("{} {} in {} of {} files. A use made by a macro, a string, reflection or a function pointer is not seen.", sites, sites == 1 ? "use" : "uses",
                 holding, files);
    return 0;
}

}  // namespace sub0canvas::app
