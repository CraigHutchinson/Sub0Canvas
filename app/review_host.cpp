#include "document_config.hpp"
#include "review_host.hpp"

#include "git_ref_document.hpp"
#include "git_source.hpp"
#include "worktree_tip.hpp"

#include <sub0canvas/anchor.hpp>
#include <sub0canvas/query.hpp>
#include <sub0canvas/visibility.hpp>
#include <sub0canvas/resolver.hpp>
#include <sub0canvas/revision_index.hpp>
#include <sub0canvas/review_commands.hpp>

#include <algorithm>
#include <chrono>
#include <format>
#include <map>
#include <memory>
#include <optional>

namespace sub0canvas::app {
namespace {

std::string trimmedRight(std::string s)
{
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return s;
}

/// A replay under the identity policy each revision committed.
RevisionIndex::Options replayOptions()
{
    RevisionIndex::Options options;
    followCommittedPolicy(options);
    return options;
}

/// The innermost block holding `line` at `revision`, by the identity the revision index gives it (it replays the file's own history), so a `blocks`
/// subscription matches. Empty when no block holds the line or the history cannot be read: the anchor still places by its quote.
std::string blockAt(const std::string& repo, const std::string& revision, const std::string& path, int line)
{
    const GitSource source(repo);
    RevisionIndex index(source, replayOptions());
    const auto state = index.at({path}, revision);
    if (!state) return {};
    const Block* innermost = nullptr;
    for (const Block* block : (*state)->index.blocks(path))
        if (block->first <= line && line <= block->last && (!innermost || block->last - block->first < innermost->last - innermost->first)) innermost = block;
    return innermost ? innermost->id : std::string{};
}

/// Places anchors against what the reader has open: the working tree on its `HEAD` (`WorktreeTip`), or `HEAD` itself where there is none (a bare
/// repository). One replay of each anchored file's history, shared by the anchors in it. Nothing is read until an anchor is asked about.
class TipPlacer
{
public:
    explicit TipPlacer(std::string repo) : repo_(std::move(repo)) {}

    std::optional<Resolution> operator()(const SourceAnchor& anchor)
    {
        if (!source_) {
            tip_ = WorktreeTip::open(repo_);
            if (!tip_) bare_.emplace(repo_);
            source_ = tip_ ? static_cast<const DocumentSource*>(tip_.get()) : &*bare_;
            index_.emplace(*source_, replayOptions());
        }
        auto& file = files_[anchor.path];
        if (!file) file = std::make_unique<File>(*index_, *source_, anchor.path, tip_ ? std::string(kWorktreeRevision) : std::string("HEAD"));
        Resolution now = file->resolver.resolve(anchor);
        if (now.reason == Reason::textUnavailable) return {};
        return now;
    }

private:
    struct File
    {
        File(RevisionIndex& index, const DocumentSource& source, const std::string& path, const std::string& revision)
            : document(index, source, {path}, revision), resolver(document)
        {
        }
        HistoryDocument document;
        AnchorResolver resolver;
    };
    std::string repo_;
    std::unique_ptr<WorktreeTip> tip_;
    std::optional<GitSource> bare_;
    const DocumentSource* source_ = nullptr;
    std::optional<RevisionIndex> index_;
    std::map<std::string, std::unique_ptr<File>> files_;
};

}  // namespace

std::expected<std::string, std::string> reviewRequest(const ReviewHost& host, std::string_view request)
{
    auto document = GitRefDocument::open(host.repo, host.document);
    if (!document) return std::unexpected(document.error());
    const bool mayWrite = reviewMayWrite(request);
    // A reading request takes no lock and writes nothing, not even the clone's id.
    const auto writer = document->writer(host.actor, mayWrite);
    if (!writer) return std::unexpected(writer.error());
    std::optional<sub0platform::FileLock> held;
    if (mayWrite) {
        auto taken = document->lock(host.actor);
        if (!taken) return std::unexpected(taken.error());
        held = std::move(*taken);
    }
    auto events = document->replay();
    if (!events) return std::unexpected(events.error());

    MemoryLog batch;
    StoreOptions options;
    options.writer = *writer;
    options.sink = &batch;
    options.clock = [clock = host.clock] {
        const auto now = clock ? std::chrono::sys_seconds{std::chrono::seconds{clock()}}
                               : std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
        return std::format("{:%FT%TZ}", now);
    };
    if (!registerSubscriptionReducers(options.registry)) return std::unexpected(std::string("the subscription reducers are already registered"));
    Store store(std::move(options));
    store.merge(std::move(*events));
    ReviewCommands commands(store, host.actor);
    TipPlacer placer(host.repo);
    commands.placeWith(std::ref(placer));
    std::string response = commands.handle(request);
    if (!batch.events().empty()) {
        if (!mayWrite) return std::unexpected(std::string("a reading request made events"));
        const auto done = document->append(*writer, batch.events(), host.local);
        if (!done) return std::unexpected("nothing was written: " + done.error());
        // Said in the answer: a reply or a state change that stayed private reads as published otherwise.
        if (*done && response.ends_with('}')) response.insert(response.size() - 1, R"(,"keptLocal":true)");
    }
    return response;
}

std::expected<std::string, std::string> lineAnchor(const std::string& repo, const std::string& path, int line)
{
    if (path.empty() || path.find_first_of("\r\n") != std::string::npos || line < 1) return std::unexpected(std::string("a file path from the repository's root and a line from 1"));
    const auto top = runGit(repo, {"rev-parse", "--show-toplevel"});
    const auto head = runGit(repo, {"rev-parse", "--verify", "HEAD"});
    if (!top || !head) return std::unexpected(std::string("an anchor needs a repository with a commit"));
    const std::string root = trimmedRight(*top), revision = trimmedRight(*head);
    const auto status = runGit(root, {"--literal-pathspecs", "status", "--porcelain", "--untracked-files=all", "--", path});
    if (!status) return std::unexpected(std::string("git status failed"));
    if (!trimmedRight(*status).empty())
        return std::unexpected(std::format("{} has uncommitted changes: an anchor names a committed line, so commit first or leave the anchor out", path));
    const auto text = runGit(root, {"cat-file", "blob", revision + ":" + path});
    if (!text) return std::unexpected(std::format("{} is not a file at HEAD (paths are from the repository's root)", path));
    const auto lineCount = std::ranges::count(*text, '\n') + (!text->empty() && text->back() != '\n' ? 1 : 0);
    if (line > lineCount) return std::unexpected(std::format("{} has {} lines: no line {}", path, lineCount, line));
    SourceAnchor anchor = makeLineAnchor(path, revision, *text, line);
    anchor.blockId = blockAt(root, revision, path, line);
    return sourceAnchorJson(anchor);
}

namespace {

/// The live claims a reader may be shown: not one on an item the query hides.
std::vector<Claim> shownClaims(const Store& store, Instant now)
{
    auto claims = liveClaims(store, now);
    const auto hidden = QueryPolicy{}.hiddenTagPrefixes;
    std::erase_if(claims, [&](const Claim& claim) { return claim.kind == TargetKind::item && hiddenStoreItem(store, hidden, claim.target); });
    return claims;
}

}  // namespace

struct ClaimReader::Read
{
    GitRefDocument document;
    Store store;
};

ClaimReader::ClaimReader(ReviewHost host) : host_(std::move(host)) {}
ClaimReader::ClaimReader(ClaimReader&&) noexcept = default;
ClaimReader& ClaimReader::operator=(ClaimReader&&) noexcept = default;
ClaimReader::~ClaimReader() = default;

std::expected<std::vector<Claim>, std::string> ClaimReader::live(Instant now)
{
    if (read_) {
        if (auto news = read_->document.refresh()) {
            read_->store.merge(std::move(*news));
            return shownClaims(read_->store, now);
        }
        read_.reset();
    }
    auto document = GitRefDocument::open(host_.repo, host_.document);
    if (!document) return std::unexpected(document.error());
    auto events = document->replay();
    if (!events) return std::unexpected(events.error());
    StoreOptions options;
    (void)registerClaimReducers(options.registry);
    read_.reset(new Read{std::move(*document), Store(std::move(options))});
    read_->store.merge(std::move(*events));
    return shownClaims(read_->store, now);
}

}  // namespace sub0canvas::app
