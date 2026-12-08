#include "document_editor.hpp"

#include "browse_session.hpp"
#include "worktree_tip.hpp"

#include "json_util.hpp"
#include "sub0canvas/content_id.hpp"

#include <sub0platform/file.hpp>

#include <simdjson.h>

#include <chrono>
#include <filesystem>
#include <format>

namespace sub0canvas::app {
namespace {

namespace fs = std::filesystem;

fs::path utf8Path(std::string_view text) { return fs::path(std::u8string(text.begin(), text.end())); }

std::unexpected<CommandRefusal> refuse(std::string code, std::string field, std::string message)
{
    return std::unexpected(CommandRefusal{std::move(code), std::move(field), std::move(message)});
}

bool holds(const fs::path& file, std::string_view textId)
{
    const auto text = sub0platform::readFile(file);
    return text && contentId(*text) == textId;
}

/// The size and time of last change of `file`: what any write to it changes, one that puts the old text back too. Empty when there is none.
std::string stampOf(const fs::path& file)
{
    std::error_code error;
    const auto size = fs::file_size(file, error);
    if (error) return {};
    const auto time = fs::last_write_time(file, error);
    if (error) return {};
    return std::format("{}:{}", size, time.time_since_epoch().count());
}

constexpr std::string_view kTemporary = ".sub0canvas-";

enum class Wrote { yes, moved, failed };

/// Replaces the text `base` of a source file at once, keeping who may read, write and run it. It goes through a temporary file beside it, under a name
/// nothing holds: a person's own files are never taken for one. A file that no longer holds `base` once the new text is on the device is left alone.
Wrote replaceFile(const fs::path& file, std::string_view base, std::string_view text)
{
    std::error_code error;
    const auto status = fs::status(file, error);
    if (error) return Wrote::moved;
    fs::path temporary;
    for (int n = 0;; ++n) {
        temporary = file;
        temporary += std::format("{}{}.tmp", kTemporary, n);
        if (!fs::exists(fs::symlink_status(temporary, error))) break;
        if (n == 100) return Wrote::failed;
    }
    Wrote wrote = Wrote::failed;
    if (sub0platform::writeFile(temporary, text)) {
        auto flush = sub0platform::AppendFile::open(temporary);
        if (flush && flush->sync()) {
            fs::permissions(temporary, status.permissions(), error);
            if (!holds(file, base)) wrote = Wrote::moved;
            else {
                fs::rename(temporary, file, error);
                if (!error) return Wrote::yes;
            }
        }
    }
    fs::remove(temporary, error);
    return wrote;
}

/// Removes what a process that ended while writing `text` to `file` left beside it.
void removeLeftovers(const fs::path& file, std::string_view text)
{
    const std::u8string start = file.filename().u8string() + std::u8string(kTemporary.begin(), kTemporary.end());
    std::error_code error;
    std::vector<fs::path> left;
    for (const auto& entry : fs::directory_iterator(file.parent_path(), error)) {
        const std::u8string name = entry.path().filename().u8string();
        if (!name.starts_with(start) || !name.ends_with(u8".tmp")) continue;
        const auto held = sub0platform::readFile(entry.path());
        if (held && text.starts_with(*held)) left.push_back(entry.path());   // anything else is someone's own
    }
    for (const fs::path& path : left) fs::remove(path, error);
}

/// The file `path` of the worktree, if it is one a view lists: so not ignored, not a link and not outside.
std::expected<std::string, CommandRefusal> listedText(const WorktreeTip& tip, const std::string& path)
{
    if (path.empty() || !io::BrowseSession::validPath(path)) return refuse("bad-request", "path", "a file path from the repository's root");
    std::size_t from = 0;
    for (;;) {
        const std::size_t slash = path.find('/', from);
        const std::string folder = from == 0 ? std::string{} : path.substr(0, from - 1);
        const std::string name = path.substr(from, slash == std::string::npos ? std::string::npos : slash - from);
        const auto listed = tip.children(folder);
        const bool there = listed && std::ranges::any_of(*listed, [&](const GitEntry& e) { return e.name == name && e.folder == (slash != std::string::npos); });
        if (!there) return refuse("not-found", "path", std::format("the working tree has no file {}", path));
        if (slash == std::string::npos) break;
        from = slash + 1;
    }
    std::error_code error;
    if (fs::file_size(utf8Path(tip.root()) / utf8Path(path), error) > io::BrowseSession::kMaxFileBytes && !error)
        return refuse("not-editable", "path", "too large to edit here");
    FileText text = tip.text(path);
    if (text.presence != Presence::present) return refuse("not-available", "path", "the file cannot be read");
    if (text.text.size() > io::BrowseSession::kMaxFileBytes) return refuse("not-editable", "path", "too large to edit here");
    if (text.text.contains('\0') || !simdjson::validate_utf8(text.text)) return refuse("not-editable", "path", "not a UTF-8 text file");
    return std::move(text.text);
}

}  // namespace

const CommandSpec& documentEditCommand()
{
    static const CommandSpec spec{"document.edit", "session-1", "edit", CommandClass::steer, "Change this file?", {"path", "ops"}};
    return spec;
}

Instant DocumentEditor::now() const
{
    if (options_.clock) return options_.clock();
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

CommandAsked DocumentEditor::bound(const std::string& session, const std::string& requestId, const std::string& digest) const
{
    return {session, options_.actor, options_.repo + '\n' + options_.document, requestId, digest};
}

std::expected<Confirmation, CommandRefusal> DocumentEditor::prepare(CommandGate& gate, const CommandAsked& asked)
{
    auto document = GitRefDocument::open(options_.repo, options_.document);
    if (!document) return refuse("not-available", "", document.error());
    auto events = document->replay();
    if (!events) return refuse("not-available", "", events.error());
    StoreOptions storeOptions;
    (void)registerCommandReducers(storeOptions.registry);
    Store store(std::move(storeOptions));
    store.merge(std::move(*events));
    const CommandReceiptsState* done = store.state().extIf<CommandReceiptsState>();
    return gate.prepare(documentEditCommand(), asked, done ? *done : CommandReceiptsState{}, now());
}

std::vector<std::string> DocumentEditor::recover(const std::string& root, const std::string& journals, const std::string& log,
                                                const CommandReceiptsState& done) const
{
    std::vector<std::string> written;
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(utf8Path(journals), error)) {
        const auto text = sub0platform::readFile(entry.path());
        if (!text) continue;
        std::string at, document, path, base, stamp, after, actor, requestId;
        try {
            json::withObject(*text, [&](simdjson::ondemand::object& object) {
                for (auto field : object) {
                    const std::string_view key = json::keyOf(field);
                    auto value = field.value();
                    if (key == "root") at = json::toString(value);
                    else if (key == "document") document = json::toString(value);
                    else if (key == "path") path = json::toString(value);
                    else if (key == "base") base = json::toString(value);
                    else if (key == "stamp") stamp = json::toString(value);
                    else if (key == "text") after = json::toString(value);
                    else if (key == "actor") actor = json::toString(value);
                    else if (key == "requestId") requestId = json::toString(value);
                }
            });
        } catch (const simdjson::simdjson_error&) {
            continue;   // not one this wrote whole
        }
        // Another working tree's, log's or writer's: only a call for those can tell whether it was recorded.
        if (at != root || document != log || actor != options_.actor) continue;
        const fs::path file = utf8Path(root) / utf8Path(path);
        removeLeftovers(file, after);
        // Recorded and not yet written: write it, if nothing has touched the file since. One touched has moved on (or was written), and stays.
        if (done.find(actor, requestId) && stampOf(file) == stamp && holds(file, base)) {
            const Wrote wrote = replaceFile(file, base, after);
            if (wrote == Wrote::failed) continue;
            if (wrote == Wrote::yes) written.push_back(path);
        }
        fs::remove(entry.path(), error);
    }
    return written;
}

std::expected<EditAnswer, CommandRefusal> DocumentEditor::edit(CommandGate& gate, const CommandAsked& asked, std::string_view confirmation,
                                                              const EditAsked& wanted)
{
    const auto unavailable = [](std::string message) { return refuse("not-available", "", std::move(message)); };
    auto document = GitRefDocument::open(options_.repo, options_.document);
    if (!document) return unavailable(document.error());
    const auto writer = document->writer(options_.actor);
    if (!writer) return unavailable(writer.error());
    const auto writing = document->lockWorktree();
    if (!writing) return unavailable(writing.error());
    const auto held = document->lock(options_.actor);
    if (!held) return unavailable(held.error());
    const auto tip = WorktreeTip::open(options_.repo);
    if (!tip) return unavailable("not a working tree with a commit");
    const auto common = gitCommonDir(options_.repo);
    if (!common) return unavailable(common.error());
    const std::string journals = *common + "/sub0canvas/pending";

    auto events = document->replay();
    if (!events) return unavailable(events.error());
    MemoryLog batch;
    StoreOptions storeOptions;
    storeOptions.writer = *writer;
    storeOptions.sink = &batch;
    const Instant at = now();
    storeOptions.clock = [at] { return std::format("{:%FT%TZ}", std::chrono::sys_seconds{std::chrono::seconds{at}}); };
    (void)registerCanvasReducers(storeOptions.registry);
    (void)registerCommandReducers(storeOptions.registry);
    Store store(std::move(storeOptions));
    store.merge(std::move(*events));
    const CommandReceiptsState* receipts = store.state().extIf<CommandReceiptsState>();
    const CommandReceiptsState done = receipts ? *receipts : CommandReceiptsState{};
    std::vector<std::string> recovered = recover(tip->root(), journals, document->name(), done);

    const CommandSpec& command = documentEditCommand();
    if (done.find(asked.actor, asked.requestId)) {
        auto again = gate.admit(command, asked, confirmation, done, at);
        if (!again) return std::unexpected(again.error());
        EditAnswer answer{again->replayed.value_or("{}"), true, false, std::move(recovered)};
        std::string path, textId;
        try {
            json::withObject(answer.result, [&](simdjson::ondemand::object& object) {
                for (auto field : object) {
                    const std::string_view key = json::keyOf(field);
                    auto value = field.value();
                    if (key == "path") path = json::toString(value);
                    else if (key == "textId") textId = json::toString(value);
                }
            });
        } catch (const simdjson::simdjson_error&) {
            return unavailable("the receipt of this request cannot be read");
        }
        answer.written = holds(utf8Path(tip->root()) / utf8Path(path), textId);
        return answer;
    }
    if (!tip->refresh()) return unavailable("the working tree cannot be read");
    const fs::path file = utf8Path(tip->root()) / utf8Path(wanted.path);
    const std::string stamp = stampOf(file);   // before the read: a write in between is then not taken for the text read
    const auto now = listedText(*tip, wanted.path);
    if (!now) return std::unexpected(now.error());

    // The canvas of this one file: its recorded edits, then what it holds now. A file never edited here starts at `HEAD`'s text, so that a client that
    // read the committed file can still be carried over an uncommitted change.
    Canvas canvas;
    CanvasEditsState recorded;
    if (const CanvasEditsState* all = store.state().extIf<CanvasEditsState>())
        for (const CanvasEdit& edit : all->edits)
            if (edit.path == wanted.path) recorded.edits.push_back(edit);
    if (recorded.edits.empty()) {
        const auto committed = tip->read({{tip->head(), wanted.path}});
        if (committed.front().presence == Presence::present) canvas.addFile(wanted.path, committed.front().text);
    } else if (auto replayed = replayEdits(canvas, recorded, document->bodies()); !replayed) {
        return unavailable(replayed.error());
    }
    adoptText(canvas, wanted.path, *now, "external");

    const auto plan = planEdit(canvas, wanted.path, wanted.base, wanted.changes, options_.actor);
    if (!plan) return refuse(plan.error().code, plan.error().field, plan.error().message);
    if (plan->after.size() > io::BrowseSession::kMaxFileBytes) return refuse("quota", "ops", "the file would be too large to edit here");
    if (const auto admitted = gate.admit(command, asked, confirmation, done, at); !admitted) return std::unexpected(admitted.error());

    const auto record = recordEdit(wanted.path, plan->before, plan->after, options_.actor, document->bodies());
    if (!record) return unavailable(record.error());
    const std::uint64_t lamport = store.emit(std::string(kCanvasEditKind), wanted.path, canvasEditJson(*record)).lamport;
    json::Writer result;
    result.beginObject().kv("path", wanted.path).kv("textId", record->result).kvBool("rebased", plan->rebased);
    result.key("event").beginObject().kv("writer", writer->writer).kv("lamport", static_cast<std::int64_t>(lamport)).endObject().endObject();
    EditAnswer answer{result.take(), false, true, std::move(recovered)};
    (void)store.emit(std::string(kCommandReceiptKind), command.id,
                     commandReceiptJson({asked.actor, asked.requestId, asked.digest, command.id, answer.result}));

    json::Writer journal;
    journal.beginObject().kv("root", tip->root()).kv("document", document->name()).kv("path", wanted.path).kv("base", contentId(plan->before))
        .kv("stamp", stamp).kv("text", plan->after).kv("actor", asked.actor).kv("requestId", asked.requestId).endObject();
    const fs::path entry = utf8Path(journals) / (contentId(document->name() + '\n' + asked.actor + '\n' + asked.requestId) + ".json");
    std::error_code error;
    fs::create_directories(entry.parent_path(), error);
    if (!sub0platform::writeFileAtomic(entry, journal.view(), true)) return unavailable("cannot write the journal in the git directory");
    if (auto appended = document->append(*writer, batch.events(), true); !appended) {
        fs::remove(entry, error);
        return unavailable("nothing was written: " + appended.error());
    }

    if (beforeWrite_) beforeWrite_();
    const Wrote wrote = replaceFile(file, contentId(plan->before), plan->after);
    if (wrote == Wrote::failed) return unavailable("recorded, and the file could not be written: it is written at the next edit");
    answer.written = wrote == Wrote::yes;
    fs::remove(entry, error);
    return answer;
}

}  // namespace sub0canvas::app
