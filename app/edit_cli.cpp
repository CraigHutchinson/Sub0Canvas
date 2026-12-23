// `sub0canvas edit` and `sub0canvas claim`: the one writer of a directory's files for agents that hold ordinary text (docs/CLI.md). Both work in any directory;
// neither needs git. The MCP server calls them; it splices and claims nothing of its own.
#include "cli_util.hpp"
#include "worktree_write.hpp"

#include "json_util.hpp"
#include "sub0canvas/content_id.hpp"

#include <sub0platform/file.hpp>

#include <simdjson.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iostream>

namespace sub0canvas::app {
namespace {

constexpr std::size_t kMaxRequestBytes = 32 * 1024 * 1024;   ///< a staged text of the largest source, escaped

std::filesystem::path pathFrom(std::string_view name) { return std::filesystem::path(std::u8string(name.begin(), name.end())); }

Instant nowSeconds() { return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

/// A path of the request: relative, inside the directory.
std::string relativePath(std::string_view path)
{
    const auto file = pathFrom(path);
    if (path.empty() || file.is_absolute()) fail("a path is relative to --root", kOperationalError);
    for (const auto& part : file)
        if (part == "..") fail("a path stays inside --root", kOperationalError);
    return std::string(path);
}

std::string textOf(const std::filesystem::path& file, std::string_view path)
{
    auto text = sub0platform::readFile(file);
    if (!text) fail(std::format("cannot read {}", path), kOperationalError);
    if (!simdjson::validate_utf8(*text)) fail(std::format("{} is not UTF-8 text", path), kOperationalError);
    return std::move(*text);
}

/// The file a path of the request names: a link is followed, and nothing outside `root` is read or written.
std::filesystem::path fileIn(const std::filesystem::path& root, std::string_view path)
{
    std::error_code error;
    const auto top = std::filesystem::canonical(root, error);
    if (error) fail("cannot resolve --root", kOperationalError);
    const auto file = std::filesystem::weakly_canonical(top / pathFrom(path), error);
    if (error) fail(std::format("cannot resolve {}", path), kOperationalError);
    const auto within = file.lexically_relative(top).generic_string();
    if (within.empty() || within == ".." || within.starts_with("../")) fail(std::format("{} leads outside --root", path), kOperationalError);
    return file;
}

/// `path` as its file is, so that one file has one name in the claims: a link is followed.
std::string canonicalPath(const std::filesystem::path& root, const std::string& path)
{
    std::error_code error;
    const auto within = fileIn(root, path).lexically_relative(std::filesystem::canonical(root, error)).generic_u8string();
    return std::string(within.begin(), within.end());
}

std::string stringOf(simdjson::dom::element object, const char* key, std::string_view otherwise = {})
{
    const auto field = object[key];
    if (field.error() == simdjson::NO_SUCH_FIELD || field.is_null()) return std::string(otherwise);
    std::string_view value;
    if (field.get_string().get(value)) fail(std::format("{} must be a string", key), kOperationalError);
    return std::string(value);
}

std::int64_t intOf(simdjson::dom::element object, const char* key)
{
    std::int64_t value = 0;
    if (object[key].get_int64().get(value)) fail(std::format("{} must be a whole number", key), kOperationalError);
    return value;
}

std::vector<simdjson::dom::element> arrayOf(simdjson::dom::element object, const char* key)
{
    std::vector<simdjson::dom::element> out;
    const auto field = object[key];
    if (field.error() == simdjson::NO_SUCH_FIELD) return out;
    simdjson::dom::array array;
    if (field.get_array().get(array)) fail(std::format("{} must be an array", key), kOperationalError);
    for (const auto entry : array) out.push_back(entry);
    return out;
}

[[noreturn]] void refuseClaimed(const SectionClaim& held, Instant now)
{
    fail(std::format("Section {}#{} is currently claimed by actor '{}' (expires in {}s); wait or coordinate before editing.", held.path, held.target,
                     held.actor, std::max<Instant>(1, held.expires - now)),
         kOperationalError);
}

/// `{path, text?, op, target, content, ensureNewline}`: the text the edit makes, written nowhere.
std::string planned(const std::filesystem::path& root, simdjson::dom::element request)
{
    SectionEdit edit;
    edit.path = relativePath(stringOf(request, "path"));
    edit.op = stringOf(request, "op", "replace");
    edit.target = stringOf(request, "target");
    edit.content = stringOf(request, "content");
    if (edit.op == "locate") {
        const std::string held = request["text"].error() == simdjson::NO_SUCH_FIELD ? textOf(fileIn(root, edit.path), edit.path) : stringOf(request, "text");
        const auto lines = targetLines(edit.path, held, edit.target);
        if (!lines) fail(lines.error(), kOperationalError);
        json::Writer found;
        found.beginObject().kv("first", lines->first).kv("last", lines->second).endObject();
        return found.take();
    }
    if (bool ensure = true; !request["ensureNewline"].get_bool().get(ensure)) edit.ensureNewline = ensure;
    const std::string text = request["text"].error() == simdjson::NO_SUCH_FIELD ? textOf(fileIn(root, edit.path), edit.path) : stringOf(request, "text");
    const auto edited = editSection(text, edit);
    if (!edited) fail(edited.error(), kOperationalError);
    json::Writer out;
    out.beginObject().kv("text", edited->text).kv("first", edited->first).kv("last", edited->last).kv("newLines", edited->newLines).endObject();
    return out.take();
}

/// `{publish, actor, writes, targets, reads, claim, release, puts}`: under the claim book's lock, every file read still holds what was read, no section
/// another actor claims is crossed and no file would be left broken, then the files are written and the claims and notes recorded. All or nothing.
std::string published(const std::filesystem::path& root, simdjson::dom::element request)
{
    const std::string actor = stringOf(request, "actor", "agent");
    auto book = ClaimBook::open(root, true);
    if (!book) fail(book.error(), kOperationalError);
    const Instant now = nowSeconds();
    for (const auto read : arrayOf(request, "reads")) {
        const std::string path = relativePath(stringOf(read, "path"));
        // Bytes, whatever they are: what was only read is compared, never decoded.
        const auto held = sub0platform::readFile(fileIn(root, path));
        if (!held || contentId(*held) != stringOf(read, "base"))
            fail(std::format("{} changed since it was read; retry", path), kOperationalError);
    }
    const auto unclaimed = [&](const std::string& path, const std::string& target) {
        for (const auto& held : book->claims(now))
            if (held.path == path && held.target == target && held.actor != actor) refuseClaimed(held, now);
    };
    // One file has one name in the claims, however the request spells it.
    const auto named = [&](simdjson::dom::element entry) { return canonicalPath(root, relativePath(stringOf(entry, "path"))); };
    for (const char* list : {"targets", "claim"})
        for (const auto entry : arrayOf(request, list)) unclaimed(named(entry), stringOf(entry, "target"));

    std::vector<FileWrite> writes;
    for (const auto entry : arrayOf(request, "writes")) {
        const std::string path = relativePath(stringOf(entry, "path")), base = stringOf(entry, "base"), text = stringOf(entry, "text");
        const FileWrite write{fileIn(root, path), base, text};
        if (!writableUnder(root, write.file)) fail(path + " is in git's folder or the claim book's: not written", kOperationalError);
        if (std::ranges::any_of(writes, [&](const FileWrite& held) { return held.file == write.file; })) fail(path + " is written twice", kOperationalError);
        if (const auto why = staleness(write)) fail(*why, kOperationalError);
        const std::string before = base.empty() ? std::string{} : textOf(write.file, path);
        if (const auto held = book->crossed(canonicalPath(root, path), before, text, actor, now)) refuseClaimed(*held, now);
        if (const auto refusal = syntaxRefusal(path, before, text)) fail(*refusal, kOperationalError);
        writes.push_back(write);
    }
    // Everything that is to be recorded is read before anything is written: a malformed entry refuses the whole request.
    using Named = std::pair<std::string, std::string>;
    std::vector<Named> taking, releasing;
    for (const auto entry : arrayOf(request, "claim")) taking.emplace_back(named(entry), stringOf(entry, "target"));
    for (const auto entry : arrayOf(request, "release")) releasing.emplace_back(named(entry), stringOf(entry, "target"));
    std::vector<LastPut> puts;
    for (const auto put : arrayOf(request, "puts"))
        puts.push_back({actor, stringOf(put, "path"), stringOf(put, "target"), stringOf(put, "sha"), static_cast<int>(intOf(put, "line")),
                        static_cast<int>(intOf(put, "lines"))});
    if (const auto published = publishFiles(writes, book->journal()); !published) fail(published.error(), kOperationalError);
    // The files are committed from here on: what cannot be recorded about it is said, never turned into a failure of the write.
    std::string warning;
    for (const auto& [path, target] : taking)
        if (const auto taken = book->take(path, target, actor, now); !taken) warning = taken.error();
    for (const auto& [path, target] : releasing)
        if (const auto released = book->release(path, target, actor, now); !released) warning = released.error();
    for (const LastPut& put : puts) book->note(put);
    if (!book->error().empty()) warning = book->error();
    json::Writer out;
    out.beginObject().kv("written", static_cast<std::int64_t>(writes.size())).kv("warning", warning).endObject();
    return out.take();
}

}  // namespace

int editCommand(int argc, char** argv)
{
    std::string root = ".";
    bool fromInput = false;
    Args args(argc, argv, 2);
    while (const auto arg = args.next()) {
        if (arg->text == "--root") root = orFail(args.value(arg->text));
        else if (arg->text == "--request" && orFail(args.value(arg->text)) == "-") fromInput = true;
        else fail("usage: sub0canvas edit --root DIR --request -");
    }
    if (!fromInput) fail("usage: sub0canvas edit --root DIR --request -");
    std::string request(kMaxRequestBytes + 1, '\0');
    std::cin.read(request.data(), static_cast<std::streamsize>(request.size()));
    request.resize(static_cast<std::size_t>(std::cin.gcount()));
    if (request.size() > kMaxRequestBytes) fail("the edit request is too large", kOperationalError);
    simdjson::dom::parser parser;
    const simdjson::padded_string storage(request);
    simdjson::dom::element parsed;
    if (parser.parse(storage).get(parsed) || !parsed.is_object()) fail("expected an edit request object", kOperationalError);
    bool publish = false;
    if (parsed["publish"].get_bool().get(publish)) publish = false;
    std::print("{}\n", publish ? published(pathFrom(root), parsed) : planned(pathFrom(root), parsed));
    return 0;
}

int claimCommand(int argc, char** argv)
{
    static constexpr const char* kUsage = "usage: sub0canvas claim take|release|list|cursor --root DIR [--actor NAME] [--ttl SECONDS] [PATH[#TARGET]]";
    std::string root = ".", actor = "agent", operation, address;
    Instant ttl = ClaimBook::kTtl;
    Args args(argc, argv, 2);
    while (const auto arg = args.next()) {
        if (arg->operand) {
            if (operation.empty()) operation = arg->text;
            else if (address.empty()) address = arg->text;
            else fail(kUsage);
        } else if (arg->text == "--root") root = orFail(args.value(arg->text));
        else if (arg->text == "--actor") actor = orFail(args.value(arg->text));
        else if (arg->text == "--ttl") ttl = static_cast<Instant>(orFail(parseCount(arg->text, orFail(args.value(arg->text)))));
        else fail(kUsage);
    }
    const bool writes = operation == "take" || operation == "release";
    if (!writes && operation != "list" && operation != "cursor") fail(kUsage);
    const auto hash = address.find('#');
    if (writes && hash == std::string::npos) fail(kUsage);
    auto book = ClaimBook::open(pathFrom(root), writes);
    if (!book) fail(book.error(), kOperationalError);
    const Instant now = nowSeconds();
    json::Writer out;
    out.beginObject();
    if (operation == "take") {
        const auto taken = book->take(canonicalPath(pathFrom(root), relativePath(address.substr(0, hash))), address.substr(hash + 1), actor, now, ttl);
        if (!taken) fail(taken.error(), kOperationalError);
        if (*taken) out.kv("holder", (*taken)->actor).kv("expiresIn", static_cast<std::int64_t>(std::max<Instant>(1, (*taken)->expires - now)));
    } else if (operation == "release") {
        if (const auto released = book->release(canonicalPath(pathFrom(root), relativePath(address.substr(0, hash))), address.substr(hash + 1), actor, now); !released)
            fail(released.error(), kOperationalError);
    } else if (operation == "list") {
        out.key("claims").beginArray();
        for (const auto& claim : book->claims(now))
            out.beginObject().kv("file", claim.path).kv("target", claim.target).kv("actor", claim.actor)
                .kv("expiresAt", static_cast<std::int64_t>(claim.expires)).endObject();
        out.endArray();
    } else if (const auto put = book->lastPut(actor, address)) {
        out.key("cursor").beginObject().kv("file", put->path).kv("target", put->target).kv("line", put->line).kv("newLineCount", put->lines)
            .kv("sha256", put->sha).endObject();
    }
    out.endObject();
    if (!book->error().empty()) fail(book->error(), kOperationalError);
    std::print("{}\n", out.take());
    return 0;
}

}  // namespace sub0canvas::app
