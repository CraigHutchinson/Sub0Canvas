#include <iostream>
#include "document_config.hpp"
#include "sub0canvas/view_definition.hpp"
// sub0canvas: the library's command line. It does the I/O the pure library may not (running git, reading files, writing stdout).
//
//   sub0canvas snapshot --repo DIR [--rev REV] [--history N] [--worktree] [--max-files N] [--max-file-bytes N] [--] PATHSPEC...
//
// Writes a viewer bundle to stdout: a JSON array of {path, text} holding layers/turn-N.json (layered-doc-1) and canvas.json. One turn per commit
// that touched the pathspec, oldest first: the last N on REV's first-parent line, a merge titled by the change it merges. With --worktree (REV is then
// HEAD) the uncommitted state of the pathspec, untracked files included and ignored ones not, is one more turn. Block identities are the library's (BlockIndex), carried across
// the commits, and a `commits` layer anchors each commit to the blocks it changed. Each turn carries only the events since the one before (`eventsFrom`) and each
// text once under its content id (`texts`). Nothing is written to disk or copied out of the
// repository beyond the bundle on stdout, whose size the limits bound (docs/AUTHORING.md section 2: a view is bounded by attention, not data).
#include <sub0canvas/content_id.hpp>
#include <sub0canvas/doc_layers.hpp>
#include <sub0canvas/hunks.hpp>

#include "cli_util.hpp"
#include "git_source.hpp"
#include "worktree_tip.hpp"
#include "json_util.hpp"
#include "scan.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <format>
#include <ranges>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

using namespace sub0canvas;

using app::eprintln;
using app::fail;

struct Options
{
    std::string repo, rev = "HEAD";
    int history = 8;
    std::size_t maxFiles = 150, maxFileBytes = 200000;
    bool worktree = false;
    std::vector<std::string> pathspecs;
};

std::string git(const Options& o, const std::vector<std::string>& args, std::string_view input = {})
{
    auto out = app::runGit(o.repo, args, input);
    if (!out) {
        std::string asked;
        for (const auto& arg : args) asked += " " + arg;
        fail("git failed:" + asked);
    }
    return std::move(*out);
}

/// `args`, narrowed to the snapshot's pathspecs.
std::vector<std::string> scoped(const Options& o, std::vector<std::string> args)
{
    const auto spec = app::pathspecArgs(o.pathspecs);
    args.insert(args.end(), spec.begin(), spec.end());
    return args;
}

/// The non-empty lines of git's output, without CRs.
std::vector<std::string> lines(const std::string& text)
{
    std::vector<std::string> out;
    for (auto l : scan::splitLines(text)) {
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (!l.empty()) out.push_back(std::move(l));
    }
    return out;
}

/// Snapshot candidates use path detection before fetching blobs. A data file is one only when the document's policy gives its language identities.
bool isSupportedPath(std::string_view path, const IdentityPolicy& identity, bool extensionless = false)
{
    const auto language = defaultLanguages().detect(path);
    const auto* provider = defaultLanguages().provider(language);
    if (provider == nullptr) {
        // `snapshot.contentLanguages: extensionless`: a name with no extension may be a script, which only its text shows (read, it is indexed or not).
        const auto name = path.substr(path.find_last_of('/') + 1);
        return extensionless && !name.empty() && !name.contains('.');
    }
    return !provider->identityKinds().defaults.empty() || !defaultLanguages().identityKinds(language, identity).empty();
}

/// Blob texts of `paths` at `rev`, none over the snapshot's limit and none binary.
std::map<std::string, std::string> readBlobs(const Options& o, const std::string& rev, const std::vector<std::string>& paths)
{
    std::vector<std::string> queried, names;
    for (const auto& path : paths) {
        if (path.find_first_of("\r\n") != std::string::npos) continue;
        queried.push_back(path);
        names.push_back(rev + ':' + path);
    }
    auto texts = app::catFileBatch(o.repo, names, o.maxFileBytes);
    if (!texts) fail(texts.error());
    std::map<std::string, std::string> out;
    for (std::size_t i = 0; i < queried.size(); ++i) {
        auto& text = (*texts)[i];
        if (text.presence == Presence::present && !text.text.contains('\0')) out.emplace(queried[i], std::move(text.text));
    }
    return out;
}

struct Commit { std::string sha, author, date, subject; };

/// What the worktree holds for `paths`, under the same bounds as a blob. A symbolic link is not followed: it could name a file outside the repository.
std::map<std::string, std::string> readWorktree(const Options& o, const std::filesystem::path& top, const std::vector<std::string>& paths)
{
    std::map<std::string, std::string> out;
    for (const auto& path : paths) {
        const auto file = top / std::filesystem::path(std::u8string(path.begin(), path.end()));
        std::error_code error;
        if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(file, error))) continue;
        const auto size = std::filesystem::file_size(file, error);
        if (error || size > o.maxFileBytes) continue;
        std::ifstream in(file, std::ios::binary);
        std::string text(static_cast<std::size_t>(size), '\0');
        if (!in.read(text.data(), static_cast<std::streamsize>(text.size())) || text.contains('\0')) continue;
        out.emplace(path, std::move(text));
    }
    return out;
}

/// The worktree's changes under the pathspec, narrowed to those a snapshot can show.
std::vector<PathChange> uncommittedChanges(const Options& o, const std::string& top, const IdentityPolicy& identity, bool extensionless)
{
    const auto changed = app::worktreeChanges(o.repo, top, app::pathspecArgs(o.pathspecs));
    if (!changed) fail("git status failed");
    std::vector<PathChange> out;
    for (const auto& [path, kind] : *changed)
        if (isSupportedPath(path, identity, extensionless)) out.push_back({kind, path, {}, 0});
    return out;
}

/// What a merge brought in: the title its message carries (a forge puts the pull request's there), else the subject of the commit it merged.
std::string mergeTitle(const Options& o, const Commit& merge, const std::string& mergedParent)
{
    const auto body = lines(git(o, {"show", "-s", "--format=%b", merge.sha}));
    if (!body.empty()) return body.front();
    const auto subject = lines(git(o, {"show", "-s", "--format=%s", mergedParent}));
    return subject.empty() ? merge.subject : subject.front();
}


int snapshot(const Options& o)
{
    // One more than asked for says whether the window cuts the pathspec's history or starts it.
    auto revs = lines(git(o, scoped(o, {"rev-list", "--first-parent", std::format("--max-count={}", o.history + 1), o.rev})));
    if (revs.empty()) fail("no commit on " + o.rev + " touches the pathspec");
    const bool cut = revs.size() > static_cast<std::size_t>(o.history);
    if (cut) revs.pop_back();
    // What the first turn finds was there already when the window cuts the history, or the commit has no parent; else that commit adds it.
    const auto firstParents = lines(git(o, {"show", "-s", "--format=%P", revs.back()}));
    const bool startsMidway = cut || firstParents.empty() || firstParents.front().empty();
    std::ranges::reverse(revs);

    std::vector<Commit> commits;
    {
        std::vector<std::string> args{"show", "-s", "--format=%H%x1f%an%x1f%aI%x1f%P%x1f%s"};
        args.insert(args.end(), revs.begin(), revs.end());
        for (const auto& l : lines(git(o, args))) {
            std::vector<std::string> f;
            std::size_t a = 0;
            for (std::size_t b; (b = l.find('\x1f', a)) != std::string::npos; a = b + 1) f.push_back(l.substr(a, b - a));
            f.push_back(l.substr(a));
            if (f.size() != 5) continue;
            Commit commit{f[0], f[1], f[2], f[4]};
            if (const auto second = f[3].find(' '); second != std::string::npos)
                commit.subject = mergeTitle(o, commit, f[3].substr(second + 1, f[3].find(' ', second + 1) - second - 1));
            commits.push_back(std::move(commit));
        }
    }
    if (commits.size() != revs.size()) fail("could not read the commits' headers");

    // Each turn follows the identity policy committed at its commit (the last commit's at --rev itself, which the pathspec may not have reached).
    std::vector<std::string> configRevs = revs;
    configRevs.back() = o.rev;
    auto configs = app::documentConfigs(o.repo, configRevs);

    std::vector<PathChange> uncommitted;
    std::filesystem::path top;
    bool worktreeRegrains = false;
    if (o.worktree) {
        const auto toplevel = lines(git(o, {"rev-parse", "--show-toplevel"}));
        if (toplevel.empty()) fail("--worktree needs a repository with a worktree");
        top = std::u8string(toplevel.front().begin(), toplevel.front().end());
        const std::string configPath{app::kDocumentConfigPath};
        const auto file = readWorktree(o, top, {configPath});
        const auto config = file.empty() ? app::DocumentConfig{} : app::parseDocumentConfig(file.begin()->second);
        uncommitted = uncommittedChanges(o, toplevel.front(), config.identity, config.contentLanguages == "extensionless");
        worktreeRegrains = !config.error.empty() || config.identity != configs.back().identity || config.contentLanguages != configs.back().contentLanguages;
        configs.push_back(config);
    }
    const std::size_t committed = revs.size();
    if (!uncommitted.empty() || worktreeRegrains) {
        revs.push_back("worktree");
        commits.push_back({"worktree", {}, {}, "Uncommitted changes"});
    }

    configs.resize(revs.size());
    if (!configs.back().error.empty()) fail(std::string(app::kDocumentConfigPath) + ": " + configs.back().error);

    BlockIndex index;
    IdentityPolicy identity;
    bool extensionless = false;   // `snapshot.contentLanguages` of the setting in force
    std::map<std::string, std::string> files;
    std::map<std::string, int> revisions;
    std::map<std::string, std::string> revisionIds, textIds;   // by path: the commit a file was last read at (opaque, A1) and its content id (computed once per change)
    std::set<std::string> textsCarried;
    std::size_t eventsCarried = 0;
    std::vector<LayerItem> commitItems;
    json::Writer bundle, log;
    bundle.beginArray();
    log.beginArray();
    std::size_t skipped = 0, unavailable = 0;
    std::set<std::string> pending;
    const app::GitSource source(o.repo);

    for (std::size_t t = 0; t < revs.size(); ++t) {
        index.setTurn(static_cast<int>(t));
        index.setBirthRevision(t == 0 && startsMidway ? kStartRevision : std::string_view{commits[t].sha});
        std::vector<std::string> fetch, removed;
        // A commit whose policy cannot be used keeps the one before it.
        const IdentityPolicy previous = identity;
        const bool wasExtensionless = extensionless;
        if (const auto& config = configs[t]; config.error.empty()) {
            identity = config.identity;
            extensionless = config.contentLanguages == "extensionless";
        } else eprintln("sub0canvas snapshot: {} at {}: {}; the policy before it stays", app::kDocumentConfigPath, revs[t].substr(0, 10), config.error);
        // The scope is listed at the first turn, and again when a new policy may take in files that were no candidates.
        if (t == 0 || identity != previous || extensionless != wasExtensionless) {
            const auto listing = source.list(revs[std::min(t, committed - 1)], o.pathspecs);
            if (!listing.known) fail("could not list the snapshot scope");
            for (const auto& path : listing.paths)
                if (isSupportedPath(path, identity, extensionless) && !files.contains(path) && (t == 0 || !isSupportedPath(path, previous, wasExtensionless))) pending.insert(path);
        }
        if (t > 0) {
            std::expected<std::vector<PathChange>, std::string> changes = uncommitted;
            if (t < committed)
                changes = gitplumbing::parseNameStatus(git(o, scoped(o, {"diff", "--name-status", "-z", "--no-renames", revs[t - 1], revs[t]})));
            if (!changes) fail(changes.error());
            for (const auto& change : *changes) {
                const auto& path = change.path;
                if (change.kind == ChangeKind::deleted) {
                    pending.erase(path);
                    if (files.contains(path)) removed.push_back(path);
                } else if (files.contains(path)) fetch.push_back(path);
                else if (isSupportedPath(path, identity, extensionless)) pending.insert(path);
            }
        }
        // The hunks of this turn: ONE `git diff -U0` between the two commits for the whole pathspec, mapped per file from the spans the blocks had before
        // the update and have after it. Only files the view holds count, so the totals reconcile with what the view shows.
        std::map<std::string, std::vector<DiffHunk>> hunks;
        const bool inWorktree = t >= committed;
        const auto read = [&](const std::vector<std::string>& paths) { return inWorktree ? readWorktree(o, top, paths) : readBlobs(o, revs[t], paths); };
        if (t > 0) {
            // Every setting of the user's that would change the shape of the patch is set here.
            std::vector<std::string> diff{"-c", "core.quotepath=off", "diff", "-U0", "--no-renames", "--no-color", "--no-ext-diff", "--no-textconv",
                                          "--inter-hunk-context=0", "--src-prefix=a/", "--dst-prefix=b/"};
            if (inWorktree) diff.push_back("HEAD");
            else diff.insert(diff.end(), {revs[t - 1], revs[t]});
            hunks = parseHunks(git(o, scoped(o, std::move(diff))));
        }
        std::map<std::string, std::vector<BlockSpan>> spansBefore;
        auto spansOf = [&](const std::string& p) {
            std::vector<BlockSpan> spans;
            for (const Block* b : index.blocks(p)) spans.push_back({b->id, b->first, b->last});
            return spans;
        };
        if (t > 0) for (const auto& p : fetch) if (hunks.contains(p)) spansBefore[p] = spansOf(p);
        // Before the turn's own changes, so a file is first regrained on the text it had.
        if (auto set = index.setIdentityPolicy(identity); !set) fail(set.error());
        const auto published = [&](const std::string& p, std::string text) {   // once the index holds it
            ++revisions[p];
            revisionIds[p] = commits[t].sha;
            textIds[p] = contentId(text);
            log.beginObject().kv("path", p).kv("by", commits[t].sha.substr(0, 10) + " " + commits[t].subject).kv("revision", revisions[p])
                .kv("base", revisions[p] - 1).kv("from", 1).kv("to", static_cast<int>(std::ranges::count(text, '\n'))).kv("delta", 0).endObject();
            files[p] = std::move(text);
        };
        const auto publish = [&](const std::string& p, std::string text) {
            index.update(p, text);
            published(p, std::move(text));
        };
        auto changed = read(fetch);
        // One change of the index, so that a block moved between its files keeps its id. A file that can no longer be read is left as an empty text, which
        // takes it out of the view where its growth puts it.
        std::vector<FileUpdate> updates;
        for (const auto& path : removed) updates.push_back({path, std::nullopt});
        const std::size_t gone = updates.size();
        for (const auto& path : fetch) {
            const auto found = changed.find(path);
            updates.push_back({path, found == changed.end() ? std::string_view{} : std::string_view{found->second}});
        }
        std::vector<std::string> unreadable;
        index.update(updates, [&](std::size_t i) {
            const std::string& path = updates[i].path;
            const auto found = i < gone ? changed.end() : changed.find(path);
            if (found != changed.end()) return published(path, std::move(found->second));
            files.erase(path);
            textIds.erase(path);
            revisionIds.erase(path);
            if (i >= gone) {
                unreadable.push_back(path);
                ++unavailable;
            }
        });
        removed.insert(removed.end(), unreadable.begin(), unreadable.end());
        while (!pending.empty() && files.size() < o.maxFiles) {
            std::vector<std::string> candidates;
            const std::size_t free = o.maxFiles - files.size();
            while (!pending.empty() && candidates.size() < free) {
                candidates.push_back(*pending.begin());
                pending.erase(pending.begin());
            }
            auto admitted = read(candidates);
            unavailable += candidates.size() - admitted.size();
            for (auto& [path, text] : admitted) publish(path, std::move(text));
        }
        skipped += pending.size();

        // This commit as an item, anchored to every block it added or changed (the turn's events), so history is a layer like any other.
        LayerItem item;
        item.layer = "commits";
        item.key = commits[t].sha;
        item.kind = t == 0 ? "base" : "commit";
        item.title = commits[t].sha.substr(0, 10) + " " + commits[t].subject;
        // The base commit "changed" everything it shows: anchoring it to every block is noise, so it gets none. Later commits look their blocks up
        // in one map per turn: BlockIndex::resolve scans every live block, and a call per event was quadratic (229 s for 19,000 files).
        if (t > 0) {
            std::map<std::string, const Block*> live;
            for (const Block* b : index.all()) live.emplace(b->id, b);
            std::set<std::string> seen;
            for (const auto& e : index.events()) {
                if (e.turn != static_cast<int>(t) || e.carry == Carry::retired || e.carry == Carry::merged || !seen.insert(e.id).second) continue;
                if (const auto b = live.find(e.id); b != live.end()) item.anchors.push_back({b->second->id, std::string{b->second->path}, b->second->first, Anchor::Confidence::exact});
            }
        }
        item.detail = inWorktree ? std::format("{}\n{} blocks added or changed", commits[t].subject, item.anchors.size())
            : std::format("{} by {} on {}\n{}\n{} blocks added or changed", commits[t].sha, commits[t].author, commits[t].date, commits[t].subject,
                          t == 0 ? std::string("(the base: every block)") : std::to_string(item.anchors.size()));
        commitItems.push_back(item);
        std::vector<LayerItem> shown(commitItems.rbegin(), commitItems.rend());
        for (auto [i, item] : std::views::enumerate(shown)) item.number = static_cast<int>(i) + 1;

        SnapshotSpec spec;
        spec.turn = static_cast<int>(t);
        if (t > 0) {
            std::size_t total = 0, outside = 0;
            std::size_t unshown = 0;
            std::set<std::string> reported;   // a span is shown on its block's event of this turn
            for (const auto& e : index.events().from(eventsCarried))
                if (e.turn == static_cast<int>(t)) reported.insert(e.id);
            for (const auto& [p, list] : hunks) {
                if (!(files.contains(p) || std::ranges::contains(removed, p))) continue;
                const auto before = spansBefore.find(p);
                const HunkMapping m = mapHunks(list, before == spansBefore.end() ? std::vector<BlockSpan>{} : before->second, spansOf(p), &reported);
                total += m.total;
                outside += m.outside;
                unshown += m.unshown;
                for (const auto& [id, spans] : m.byBlock) spec.blockHunks[id] = spans;
            }
            spec.hunkCounts = HunkCounts{total, outside, unshown};
        }
        spec.files = files;
        spec.revisions = revisions;
        spec.revisionIds = revisionIds;
        spec.textIds = textIds;
        spec.layers = {{"commits", shown}};
        spec.layerMeta = {{"commits", {"Commits", "The commits of the view, each anchored to the blocks it added or changed.", "sub0canvas snapshot"}}};
        spec.policies = {{"snapshot", "sub0canvas-snapshot@1"}, {"reconcile", "reconcile@1"}};
        spec.eventsFrom = eventsCarried;
        spec.textsCarried = &textsCarried;
        const std::string turn = layeredJson(spec, index);
        eventsCarried = index.events().size();
        bundle.beginObject().kv("path", std::format("layers/turn-{}.json", t)).kv("text", turn).endObject();
    }
    log.endArray();
    json::Writer canvas;
    canvas.beginObject().key("files").beginObject();
    for (const auto& [p, r] : revisions) canvas.kv(p, r);
    canvas.endObject().kvRaw("log", log.view()).endObject();
    bundle.beginObject().kv("path", "canvas.json").kv("text", canvas.take()).endObject().endArray();

    const std::string out = bundle.take();
    std::fwrite(out.data(), 1, out.size(), stdout);
    eprintln("sub0canvas snapshot: {} turns, {} files, {} file-turns omitted at capacity, {} unavailable, binary or oversized blob revisions, {} bytes",
             revs.size(), files.size(), skipped, unavailable, out.size());
    return 0;
}

Options parse(int argc, char** argv)
{
    Options o;
    app::Args args(argc, argv, 2);
    while (const auto arg = args.next()) {
        const std::string& a = arg->text;
        auto next = [&] { return app::orFail(args.value(a)); };
        if (arg->operand) o.pathspecs.push_back(a);
        else if (a == "--repo") o.repo = next();
        else if (a == "--rev") o.rev = next();
        else if (a == "--history") {
            const auto turns = app::orFail(app::parseCount(a, next()));
            if (turns < 1 || turns > 200) fail("--history is 1..200");
            o.history = static_cast<int>(turns);
        } else if (a == "--worktree") o.worktree = true;
        else if (a == "--max-files") o.maxFiles = app::orFail(app::parseCount(a, next()));
        else if (a == "--max-file-bytes") o.maxFileBytes = app::orFail(app::parseCount(a, next()));
        else fail("unknown option " + a);
    }
    if (o.repo.empty()) fail("snapshot needs --repo DIR");
    if (o.pathspecs.empty()) fail("snapshot needs at least one pathspec: a view is scoped, never the whole repository");
    if (o.worktree && o.rev != "HEAD") fail("--worktree shows what HEAD's checkout holds: it takes no --rev");
    app::orFail(app::requireValue("--repo", o.repo));
    app::orFail(app::requireRevision("--rev", o.rev));
    for (const auto& p : o.pathspecs) app::orFail(app::requireValue("a pathspec", p));
    return o;
}

}  // namespace

namespace sub0canvas::app {
int historyCommand(int argc, char** argv);
int serveCommand(int argc, char** argv);
int coverageCommand(int argc, char** argv);
int declaredCommand(int argc, char** argv);
int usesCommand(int argc, char** argv);
int foldCommand(int argc, char** argv);
int reviewCommand(int argc, char** argv);
int scopeCommand(int argc, char** argv);
int editCommand(int argc, char** argv);
int claimCommand(int argc, char** argv);
}

int main(int argc, char** argv)
{
    namespace app = sub0canvas::app;
    using app::eprintln;
    using app::fail;
    const std::string command = argc < 2 ? std::string{} : argv[1];
    if (command == "view" && argc == 2) {
        std::string request(1024 * 1024 + 1, '\0');
        std::cin.read(request.data(), static_cast<std::streamsize>(request.size()));
        request.resize(static_cast<std::size_t>(std::cin.gcount()));
        const auto output = sub0canvas::evaluateViewJson(request);
        if (!output) {
            std::println(stderr, "{}", output.error());
            return 2;
        }
        std::println("{}", *output);
        return 0;
    }
    if (command != "snapshot" && command != "history" && command != "serve" && command != "coverage" && command != "declared" && command != "uses" && command != "fold" && command != "review" && command != "scope" && command != "edit" && command != "claim") {
        eprintln("usage: sub0canvas snapshot --repo DIR [--rev REV] [--history N] [--worktree] [--max-files N] [--max-file-bytes N] [--] PATHSPEC...");
        eprintln("       sub0canvas history --repo DIR [--rev REV] [--max N] [--checkpoint N] [--no-follow] [--name NAME]... [--blocks | --blocks-binary | --blocks-native | --blocks-json] [--] PATH...");
        eprintln("       sub0canvas serve [--repo NAME=DIR]... [--archive DIR] [--live ROOT ...]   (requests on standard input: docs/QUERY.md section 10)");
        eprintln("       sub0canvas coverage [--repo DIR] [--rev REV] [--json] [--] [PATHSPEC...]");
        eprintln("       sub0canvas declared [--repo DIR] [--rev REV] [--json] [--] [PATHSPEC...]");
        eprintln("       sub0canvas uses NAME [--repo DIR] [--rev REV] [--json] [--] [PATHSPEC...]");
        eprintln("       sub0canvas fold FILE [LEVEL] [--fold TARGET LEVEL]... [--file FILE]... [--workspace-budget BYTES]");
        eprintln("       sub0canvas fold DIR [LEVEL] [--fold ADDRESS LEVEL]... [--rev REVISION]   (sub0canvas fold --help)");
        eprintln("       sub0canvas fold --request < request.json");
        eprintln("       sub0canvas view < request.json");
        eprintln("       sub0canvas edit --root DIR --request - < request.json");
        eprintln("       sub0canvas claim take|release|list|cursor --root DIR [--actor NAME] [--ttl SECONDS] [PATH[#TARGET]]");
        eprintln("       sub0canvas review <command> --as person/NAME|agent/NAME ...   (sub0canvas review --help)");
        eprintln("       sub0canvas scope <command> ...    (sub0canvas scope --help)");
        return 2;
    }
    try {
        if (!app::setBinaryStdout()) fail("could not set binary output mode");   // the output is bytes
        if (command == "scope") return app::scopeCommand(argc, argv);
        if (command == "edit") return app::editCommand(argc, argv);
        if (command == "claim") return app::claimCommand(argc, argv);
        if (command == "review") return sub0canvas::app::reviewCommand(argc, argv);
        if (command == "serve") return sub0canvas::app::serveCommand(argc, argv);
        if (command == "coverage") return sub0canvas::app::coverageCommand(argc, argv);
        if (command == "declared") return sub0canvas::app::declaredCommand(argc, argv);
        if (command == "uses") return sub0canvas::app::usesCommand(argc, argv);
        if (command == "fold") return sub0canvas::app::foldCommand(argc, argv);
        if (command == "history") return sub0canvas::app::historyCommand(argc, argv);
        return snapshot(parse(argc, argv));
    } catch (const app::CliError& error) {
        eprintln("sub0canvas: {}", error.message);
        return error.code;
    }
}
