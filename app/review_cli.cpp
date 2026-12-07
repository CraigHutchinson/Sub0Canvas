// `sub0canvas review`: the command line over `review-1` (sub0canvas/review_commands.hpp) and the git-ref log (git_ref_document.hpp); docs/AGENT_REVIEW.md
// section 7. It turns flags into one request, or reads request lines with --stdin; takes the writer's lock for a command that may add events; replays both
// stores as one cut; runs the pure handler; and appends what the handler made. It never fetches or pushes.
#include "cli_util.hpp"
#include "git_ref_document.hpp"
#include "git_source.hpp"

#include "json_util.hpp"

#include <sub0canvas/anchor.hpp>
#include <sub0canvas/resolver.hpp>
#include <sub0canvas/revision_index.hpp>
#include <sub0canvas/review_commands.hpp>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <format>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace sub0canvas::app {

namespace {

constexpr std::string_view kHelp = R"(sub0canvas review - take part in a code review round. Comments live in this git repository; nothing is sent anywhere.

usage: sub0canvas review <command> --as <actor> [flags]
       sub0canvas review --stdin --as <actor>          (one review-1 JSON request per line)

Always pass --as, your own name: person/<name> or agent/<name>. Every command prints one line of JSON. "ok":true means it worked;
"ok":false carries error.code, error.field and error.message saying what to fix. Exit code: 0 ok, 2 bad request, 1 could not run.

commands (flags in [] are optional):
  subscribe    --sub <id> [--from start|now]     start following the review; use your own short id. Run once, before inbox.
  inbox        --sub <id> [--limit <n>] [--cursor <next>]
               [--wait [--timeout <seconds>]]  wait until another actor has written something not acknowledged: exit 0 with it,
               124 when the timeout passes first (the empty inbox is printed). Without --timeout it waits for ever.
               what others did that you have not acknowledged. Each item has its "key". The last page also has "frontier".
  list         [--limit <n>] [--cursor <next>]   every comment and reply, with its state
  comment      --body <text> [--title <text>] [--anchor <path>:<line>] [--key <key>]
               a new comment; --anchor points it at a committed line of a file
  reply        --to <key> --body <text> [--key <key>]
  state        --key <key> --state open|held|done|verified|dropped [--reason <text>]     (--reason is required for done and dropped)
  acknowledge  --sub <id> --frontier '<the frontier JSON object from inbox>'
               marks what that inbox showed as seen. Pass the whole object, in single quotes.
  unsubscribe  --sub <id>

common flags:
  --repo <dir>   the repository (default: the current directory)
  --doc <name>   the review document (default: .sub0canvas/config.json "document", else main)
  --local        keep what this command writes in the private store, which is never pushed
  --body-file <file>, --frontier-file <file>     read that value from a file ("-": standard input)

one round: subscribe, then inbox, then for each item: do the work, reply, and set its state; then acknowledge with the inbox's frontier.
)";

struct Common
{
    std::string repo = ".", doc, actor;
    bool local = false, fromStdin = false;
};

std::string readAll(const std::string& source)
{
    if (source == "-") return {std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>()};
    std::ifstream in(source, std::ios::binary);
    if (!in) fail("cannot read " + source);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::string trimmedRight(std::string s)
{
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return s;
}

/// The innermost block holding `line` at `revision`, by the identity the revision index gives it (it replays the file's own history), so a `blocks`
/// subscription matches. Empty when no block holds the line or the history cannot be read: the anchor still places by its quote.
std::string blockAt(const std::string& repo, const std::string& revision, const std::string& path, int line)
{
    const GitSource source(repo);
    RevisionIndex index(source);
    const auto state = index.at({path}, revision);
    if (!state) return {};
    const Block* innermost = nullptr;
    for (const Block* block : (*state)->index.blocks(path))
        if (block->first <= line && line <= block->last && (!innermost || block->last - block->first < innermost->last - innermost->first)) innermost = block;
    return innermost ? innermost->id : std::string{};
}

/// `path:line` of a committed, unchanged file as the anchor object of a request.
std::string anchorFor(const std::string& repo, const std::string& spec)
{
    const std::size_t colon = spec.rfind(':');
    int line = 0;
    if (colon != std::string::npos) {
        const auto [end, ec] = std::from_chars(spec.data() + colon + 1, spec.data() + spec.size(), line);
        if (ec != std::errc{} || end != spec.data() + spec.size()) line = 0;
    }
    if (colon == std::string::npos || colon == 0 || line < 1) fail("--anchor is <path>:<line>, for example src/calc.cpp:12");
    std::string path = spec.substr(0, colon);
    std::ranges::replace(path, '\\', '/');
    orFail(requireSafe("--anchor", path));
    const auto top = runGit(repo, "rev-parse --show-toplevel");
    const auto head = runGit(repo, "rev-parse --verify HEAD");
    if (!top || !head) fail("--anchor needs a repository with a commit", kOperationalError);
    const std::string root = trimmedRight(*top), revision = trimmedRight(*head);
    const auto status = runGit(root, "status --porcelain --untracked-files=all -- \"" + path + "\"");
    if (!status) fail("git status failed", kOperationalError);
    if (!trimmedRight(*status).empty()) fail(std::format("{} has uncommitted changes: an anchor names a committed line, so commit first or leave --anchor out", path));
    const auto text = runGit(root, "cat-file blob \"" + revision + ":" + path + "\"");
    if (!text) fail(std::format("{} is not a file at HEAD (paths are from the repository's root)", path));
    const auto lineCount = std::ranges::count(*text, '\n') + (!text->empty() && text->back() != '\n' ? 1 : 0);
    if (line > lineCount) fail(std::format("{} has {} lines: no line {}", path, lineCount, line));
    SourceAnchor anchor = makeLineAnchor(path, revision, *text, line);
    anchor.blockId = blockAt(root, revision, path, line);
    return sourceAnchorJson(anchor);
}

/// The request the flags describe. Which members the operation takes is the handler's to say, so a wrong flag gets its message.
std::string requestFrom(const std::string& op, const std::map<std::string, std::string>& flags, const Common& common)
{
    json::Writer w;
    w.beginObject().kv("op", op);
    for (const auto& [name, value] : flags) {
        if (name == "limit") {
            std::int64_t n = 0;
            const auto [end, ec] = std::from_chars(value.data(), value.data() + value.size(), n);
            if (ec != std::errc{} || end != value.data() + value.size()) fail("--limit is a whole number");
            w.key("limit").num(n);
        } else if (name == "anchor") {
            w.kvRaw("anchor", anchorFor(common.repo, value));
        } else if (name == "frontier" || name == "query") {
            // The JSON is checked by being read here, so a mangled quote is reported as that and cannot break the request around it.
            const std::string text = trimmedRight(value);
            try {
                json::withObject(text, [](simdjson::ondemand::object& obj) {
                    for (auto f : obj) (void)f.value().raw_json();
                });
            } catch (const simdjson::simdjson_error&) {
                fail(std::format("--{} is not a JSON object: pass it whole, in single quotes (or use --{}-file)", name, name));
            }
            std::string oneLine = text;
            std::ranges::replace(oneLine, '\n', ' ');
            w.kvRaw(name, oneLine);
        } else if (name == "detail") {
            w.key("detail").boolean(value != "false");
        } else {
            w.kv(name, value);
        }
    }
    w.endObject();
    return w.take();
}

void print(const std::string& response)
{
    const std::string out = response + "\n";
    std::fwrite(out.data(), 1, out.size(), stdout);
    std::fflush(stdout);
}

/// Places anchors at `HEAD`: one replay of each anchored file's history, shared by the anchors in it. Nothing is read until an anchor is asked about.
class HeadPlacer
{
public:
    explicit HeadPlacer(std::string repo) : repo_(std::move(repo)) {}

    std::optional<Resolution> operator()(const SourceAnchor& anchor)
    {
        if (!source_) {
            // Anchor paths are from the root; a bare repository has no working tree to find it from, and needs none.
            const auto top = runGit(repo_, "rev-parse --show-toplevel");
            source_.emplace(top ? trimmedRight(*top) : repo_);
            index_.emplace(*source_);
        }
        auto& file = files_[anchor.path];
        if (!file) file = std::make_unique<File>(*index_, *source_, anchor.path);
        Resolution now = file->resolver.resolve(anchor);
        if (now.reason == Reason::textUnavailable) {
            // `GitSource::read` cannot tell a removed path from a missing object; the tree listing can.
            const Listing listed = source_->list(file->document.revision(), {anchor.path});
            if (!listed.known || !listed.paths.empty()) return {};
            now.reason = Reason::fileGone;
            now.detail = std::format("{} does not exist at revision {}", anchor.path, file->document.revision());
        }
        return now;
    }

private:
    struct File
    {
        File(RevisionIndex& index, const GitSource& source, const std::string& path) : document(index, source, {path}, "HEAD"), resolver(document) {}
        HistoryDocument document;
        AnchorResolver resolver;
    };
    std::string repo_;
    std::optional<GitSource> source_;
    std::optional<RevisionIndex> index_;
    std::map<std::string, std::unique_ptr<File>> files_;
};

/// One request against the log; the process's exit code for it.
int run(const std::string& request, const Common& common, std::string* answer = nullptr)
{
    auto document = GitRefDocument::open(common.repo, common.doc);
    if (!document) fail(document.error(), kOperationalError);
    const bool mayWrite = reviewMayWrite(request);
    // A reading command takes no lock and writes nothing, not even the clone's id.
    const auto writer = document->writer(common.actor, mayWrite);
    if (!writer) fail(writer.error(), kOperationalError);
    std::optional<sub0platform::FileLock> held;
    if (mayWrite) {
        auto taken = document->lock(common.actor);
        if (!taken) fail(taken.error(), kOperationalError);
        held = std::move(*taken);
    }
    auto events = document->replay();
    if (!events) fail(events.error(), kOperationalError);

    MemoryLog batch;
    StoreOptions options;
    options.writer = *writer;
    options.sink = &batch;
    options.clock = [] { return std::format("{:%FT%TZ}", std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now())); };
    if (!registerSubscriptionReducers(options.registry)) fail("the subscription reducers are already registered", kOperationalError);
    Store store(std::move(options));
    store.merge(std::move(*events));
    ReviewCommands commands(store, common.actor);
    HeadPlacer placer(common.repo);
    commands.placeWith(std::ref(placer));
    const std::string response = commands.handle(request);
    if (!batch.events().empty()) {
        if (!mayWrite) fail("a reading command made events", kOperationalError);
        if (auto done = document->append(*writer, batch.events(), common.local); !done) fail("nothing was written: " + done.error(), kOperationalError);
    }
    if (answer != nullptr) *answer = response;
    else print(response);
    return response.starts_with(R"({"schema":"review-1","ok":true)") ? 0 : kUsageError;
}

/// Asks the inbox again every second until it lists an item (0), the timeout passes (124) or the request fails (its own code).
int waitForNews(const std::string& request, const Common& common, std::optional<std::chrono::seconds> timeout)
{
    const auto start = std::chrono::steady_clock::now();
    for (;;) {
        std::string response;
        const int code = run(request, common, &response);
        const bool quiet = code == 0 && response.find(R"("counts":{"items":0,)") != std::string::npos;
        const bool late = timeout && std::chrono::steady_clock::now() - start >= *timeout;
        if (!quiet || late) {
            print(response);
            return quiet ? 124 : code;
        }
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
}

}  // namespace

int reviewCommand(int argc, char** argv)
{
    Common common;
    std::string op;
    std::map<std::string, std::string> flags;
    bool wait = false;
    std::optional<std::chrono::seconds> timeout;
    Args args(argc, argv, 2);
    while (const auto arg = args.next()) {
        const std::string& a = arg->text;
        auto next = [&] { return orFail(args.value(a)); };
        if (a == "--help" || a == "-h" || (arg->operand && a == "help")) {
            std::fwrite(kHelp.data(), 1, kHelp.size(), stdout);
            return 0;
        }
        if (arg->operand) {
            if (!op.empty()) fail(std::format("one command at a time: {} and {} (is a value missing its quotes?)", op, a));
            op = a;
        } else if (a == "--repo") common.repo = next();
        else if (a == "--doc") common.doc = next();
        else if (a == "--as") common.actor = next();
        else if (a == "--local") common.local = true;
        else if (a == "--stdin") common.fromStdin = true;
        else if (a == "--wait") wait = true;
        else if (a == "--timeout") {
            const std::string value = next();
            unsigned seconds = 0;
            const auto [end, ec] = std::from_chars(value.data(), value.data() + value.size(), seconds);
            if (ec != std::errc{} || end != value.data() + value.size()) fail("--timeout is a whole number of seconds");
            timeout = std::chrono::seconds(seconds);
        }
        else if (a == "--brief") flags["detail"] = "false";
        else if (a == "--body-file") flags["body"] = trimmedRight(readAll(next()));
        else if (a == "--frontier-file") flags["frontier"] = readAll(next());
        else {
            static constexpr std::string_view kValueFlags[] = {"--sub",    "--owner", "--from",  "--query",  "--title", "--body",   "--anchor", "--key",
                                                               "--format", "--to",    "--state", "--reason", "--limit", "--cursor", "--frontier"};
            if (std::ranges::find(kValueFlags, a) == std::end(kValueFlags)) fail(std::format("unknown option {} (see sub0canvas review --help)", a));
            flags[a.substr(2)] = next();
        }
    }
    if (op.empty() && !common.fromStdin) {
        std::fwrite(kHelp.data(), 1, kHelp.size(), stderr);
        return kUsageError;
    }
    const bool person = common.actor.starts_with("person/") && common.actor.size() > 7, agent = common.actor.starts_with("agent/") && common.actor.size() > 6;
    if (!person && !agent) fail("--as is required: your own name, as person/<name> or agent/<name>");
    orFail(requireSafe("--repo", common.repo));
    if (timeout && !wait) fail("--timeout goes with --wait");
    if (wait && (common.fromStdin || op != "inbox" || flags.contains("cursor"))) fail("--wait is only for inbox, without --cursor or --stdin");
    if (wait) return waitForNews(requestFrom(op, flags, common), common, timeout);
    if (!common.fromStdin) return run(requestFrom(op, flags, common), common);
    if (!op.empty() || !flags.empty()) fail("--stdin takes its requests from standard input: give no command or command flags");
    int worst = 0;
    for (std::string line; std::getline(std::cin, line);) {
        line = trimmedRight(line);
        if (line.empty()) continue;
        worst = std::max(worst, run(line, common));
    }
    return worst;
}

}  // namespace sub0canvas::app
