#include "document_editor.hpp"

#include "browse_session.hpp"
#include "worktree_tip.hpp"

#include "json_util.hpp"
#include "sub0canvas/content_id.hpp"

#include <cstdint>
#include <sub0platform/file.hpp>

#include <simdjson.h>

#include <chrono>
#include <filesystem>
#include <format>
#include <map>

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
    bool onDevice = false;
    if (sub0platform::writeFile(temporary, text)) {
        auto flush = sub0platform::AppendFile::open(temporary);
        onDevice = flush && flush->sync();
    }   // closed here: Windows renames no file that is still open
    if (onDevice) {
        fs::permissions(temporary, status.permissions(), error);
        if (!holds(file, base)) wrote = Wrote::moved;
        else {
            fs::rename(temporary, file, error);
            if (!error) return Wrote::yes;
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
    const auto listed = tip.entry(path);
    if (!listed || listed->folder) return refuse("not-found", "path", std::format("the working tree has no file {}", path));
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

namespace {

/// A file's recorded edits replayed, kept for the next edit of it.
struct ReplayedFile
{
    Canvas canvas;
    std::size_t applied = 0;   ///< how many of the file's recorded edits `canvas` holds
};

/// A canvas holds every revision's text: past this many bytes of them (counted roughly) one is built again for each edit and not held between.
constexpr std::size_t kKeptRevisionBytes = std::size_t{64} << 20;

}  // namespace

struct DocumentEditor::Opened
{
    GitRefDocument document;
    WriterId writer;
    Instant at = 0;             ///< the time of the request being done, for what the store stamps
    MemoryLog batch{};          ///< what the store has emitted for it
    std::optional<Store> store{};
    bool read = false;          ///< whether the store holds the log
    std::unique_ptr<WorktreeTip> tip{};
    std::string namedAt{};      ///< the commit at which the log's name was last settled
    std::map<std::string, ReplayedFile, std::less<>> files{};   ///< by path
    std::size_t kept = 0;                                       ///< the revision bytes `files` holds, roughly

    /// The canvas of `path`'s recorded edits, brought up to date; null when none are recorded.
    [[nodiscard]] std::expected<ReplayedFile*, std::string> replayed(const std::string& path)
    {
        const CanvasEditsState* all = store->state().extIf<CanvasEditsState>();
        if (!all) return nullptr;
        if (kept > kKeptRevisionBytes) {
            files.clear();
            kept = 0;
        }
        ReplayedFile& file = files[path];
        CanvasEditsState news;
        std::size_t seen = 0;
        for (const CanvasEdit& edit : all->edits)   // only ever added to at the end: a late event makes a new store, and with it no canvases
            if (edit.path == path && ++seen > file.applied) news.edits.push_back(edit);
        if (seen == 0) {
            files.erase(path);
            return nullptr;
        }
        if (auto done = replayEdits(file.canvas, news, document.bodies()); !done) {
            files.erase(path);
            return std::unexpected(done.error());
        }
        file.applied = seen;
        kept += news.edits.size() * file.canvas.text(path).size();
        return &file;
    }

    /// An empty store: the log is read into it by `catchUp`.
    void forgetEvents()
    {
        StoreOptions storeOptions;
        storeOptions.writer = writer;
        storeOptions.sink = &batch;
        storeOptions.retainEvents = false;   // a late event is dropped and counted, and the log read again
        storeOptions.clock = [this] { return std::format("{:%FT%TZ}", std::chrono::sys_seconds{std::chrono::seconds{at}}); };
        (void)registerCanvasReducers(storeOptions.registry);
        (void)registerCommandReducers(storeOptions.registry);
        store.emplace(std::move(storeOptions));
        read = false;
        files.clear();
        kept = 0;
    }

    [[nodiscard]] const CommandReceiptsState& receipts() const
    {
        static const CommandReceiptsState none;
        const CommandReceiptsState* held = store->state().extIf<CommandReceiptsState>();
        return held ? *held : none;
    }
};

DocumentEditor::DocumentEditor(EditorOptions options) : options_(std::move(options)) {}
DocumentEditor::DocumentEditor(DocumentEditor&&) noexcept = default;
DocumentEditor& DocumentEditor::operator=(DocumentEditor&&) noexcept = default;
DocumentEditor::~DocumentEditor() = default;

std::expected<DocumentEditor::Opened*, std::string> DocumentEditor::openLog(bool write)
{
    if (opened_ && write && opened_->writer.ns.empty()) opened_.reset();   // opened to read only, in a clone with no writer id yet
    if (opened_) return opened_.get();
    auto document = GitRefDocument::open(options_.repo, options_.document);
    if (!document) return std::unexpected(document.error());
    auto writer = document->writer(options_.actor, write);
    if (!writer) return std::unexpected(writer.error());
    opened_.reset(new Opened{std::move(*document), std::move(*writer)});
    opened_->forgetEvents();
    return opened_.get();
}

std::expected<DocumentEditor::Opened*, std::string> DocumentEditor::followHead(const std::string& head)
{
    if (!options_.document.empty() || opened_->namedAt == head) return opened_.get();
    const auto named = GitRefDocument::open(options_.repo, {});
    if (!named) return std::unexpected(named.error());
    if (named->name() != opened_->document.name()) {
        auto tip = std::move(opened_->tip);
        opened_.reset();
        const auto log = openLog(true);
        if (!log) return std::unexpected(log.error());
        opened_->tip = std::move(tip);
    }
    opened_->namedAt = head;
    return opened_.get();
}

std::expected<void, std::string> DocumentEditor::catchUp()
{
    if (opened_->read) {
        if (auto news = opened_->document.refresh()) {
            opened_->store->merge(std::move(*news));
            if (opened_->store->droppedLate() == 0) return {};   // else one sorts among those folded: another writer wrote without having seen them
        }
        opened_->forgetEvents();
    }
    auto events = opened_->document.replay();
    if (!events) return std::unexpected(events.error());
    opened_->store->merge(std::move(*events));
    opened_->read = true;
    return {};
}

std::expected<Confirmation, CommandRefusal> DocumentEditor::prepare(CommandGate& gate, const CommandAsked& asked)
{
    const auto log = openLog(false);
    if (!log) return refuse("not-available", "", log.error());
    if (const auto read = catchUp(); !read) return refuse("not-available", "", read.error());
    return gate.prepare(documentEditCommand(), asked, (*log)->receipts(), now());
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
    auto log = openLog(true);
    if (!log) return unavailable(log.error());
    const auto writing = (*log)->document.lockWorktree();
    if (!writing) return unavailable(writing.error());
    if (!(*log)->tip) (*log)->tip = WorktreeTip::open(options_.repo);
    if (!(*log)->tip) return unavailable("not a working tree with a commit");
    if (!(*log)->tip->refresh(wanted.path)) return unavailable("the working tree cannot be read");
    log = followHead((*log)->tip->head());
    if (!log) return unavailable(log.error());
    Opened& opened = **log;
    GitRefDocument* const document = &opened.document;
    WorktreeTip* const tip = opened.tip.get();
    const auto held = document->lock(options_.actor);
    if (!held) return unavailable(held.error());
    const std::string journals = document->commonDir() + "/sub0canvas/pending";

    if (const auto read = catchUp(); !read) return unavailable(read.error());
    Store& store = *opened.store;
    const Instant at = opened.at = now();
    const CommandReceiptsState& done = opened.receipts();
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
        if (tip->refresh(path)) answer.head = tip->head();
        return answer;
    }
    if (!recovered.empty() && !tip->refresh(wanted.path)) return unavailable("the working tree cannot be read");   // recovery wrote since it was read
    const fs::path file = utf8Path(tip->root()) / utf8Path(wanted.path);
    const std::string stamp = stampOf(file);   // before the read: a write in between is then not taken for the text read
    const auto now = listedText(*tip, wanted.path);
    if (!now) return std::unexpected(now.error());

    // The canvas of this one file: its recorded edits, then what it holds now. A file never edited here starts at `HEAD`'s text, so that a client that
    // read the committed file can still be carried over an uncommitted change.
    const auto recorded = opened.replayed(wanted.path);
    if (!recorded) return unavailable(recorded.error());
    Canvas fresh;
    if (!*recorded) {
        const auto committed = tip->read({{tip->head(), wanted.path}});
        if (committed.front().presence == Presence::present) fresh.addFile(wanted.path, committed.front().text);
    }
    const auto plan = [&] {   // a scope of its own: the canvas is back as it was before anything can drop it
        Canvas& canvas = *recorded ? (*recorded)->canvas : fresh;
        CanvasTrial trial(canvas);   // what is on disk now is this request's, and is taken off again
        adoptText(canvas, wanted.path, *now, "external");
        return planEdit(canvas, wanted.path, wanted.base, wanted.changes, options_.actor);
    }();

    if (!plan) return refuse(plan.error().code, plan.error().field, plan.error().message);
    if (plan->after.size() > io::BrowseSession::kMaxFileBytes) return refuse("quota", "ops", "the file would be too large to edit here");
    if (const auto admitted = gate.admit(command, asked, confirmation, done, at); !admitted) return std::unexpected(admitted.error());

    const auto record = recordEdit(wanted.path, plan->before, plan->after, options_.actor, document->bodies());
    if (!record) return unavailable(record.error());
    // From here the store holds events the log does not: unless the log takes them, what was read is dropped and read again.
    struct Forget
    {
        std::unique_ptr<Opened>& opened;
        bool keep = false;
        ~Forget() { if (!keep) opened.reset(); }
    } unrecorded{opened_};
    const std::string head = tip->head(), root = tip->root();
    opened.batch = {};
    const std::uint64_t lamport = store.emit(std::string(kCanvasEditKind), wanted.path, canvasEditJson(*record)).lamport;
    json::Writer result;
    result.beginObject().kv("path", wanted.path).kv("textId", record->result).kvBool("rebased", plan->rebased);
    result.key("event").beginObject().kv("writer", opened.writer.writer).kv("lamport", static_cast<std::int64_t>(lamport)).endObject().endObject();
    EditAnswer answer{result.take(), false, true, std::move(recovered), head};
    (void)store.emit(std::string(kCommandReceiptKind), command.id,
                     commandReceiptJson({asked.actor, asked.requestId, asked.digest, command.id, answer.result}));

    json::Writer journal;
    journal.beginObject().kv("root", root).kv("document", document->name()).kv("path", wanted.path).kv("base", contentId(plan->before))
        .kv("stamp", stamp).kv("text", plan->after).kv("actor", asked.actor).kv("requestId", asked.requestId).endObject();
    const fs::path entry = utf8Path(journals) / (contentId(document->name() + '\n' + asked.actor + '\n' + asked.requestId) + ".json");
    std::error_code error;
    fs::create_directories(entry.parent_path(), error);
    if (!sub0platform::writeFileAtomic(entry, journal.view(), true)) return unavailable("cannot write the journal in the git directory");
    if (auto appended = document->append(opened.writer, opened.batch.events(), true); !appended) {
        fs::remove(entry, error);
        return unavailable("nothing was written: " + appended.error());
    }
    unrecorded.keep = true;
    document->holdAppended();

    if (beforeWrite_) beforeWrite_();
    const Wrote wrote = replaceFile(file, contentId(plan->before), plan->after);
    if (wrote == Wrote::failed) return unavailable("recorded, and the file could not be written: it is written at the next edit");
    answer.written = wrote == Wrote::yes;
    fs::remove(entry, error);
    return answer;
}

}  // namespace sub0canvas::app
