#include "scope_dir.hpp"

#include "cli_util.hpp"
#include "filesystem_source.hpp"
#include "source_publication.hpp"

#include "file_log.hpp"
#include "scan.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <fstream>
#include <limits>
#include <system_error>
#include <vector>

namespace sub0canvas::app {

namespace {

namespace fs = std::filesystem;

/// A part of a scope name, or a writer id used as a file name: letters, digits, `-`, `_`, `.`, not starting or ending with a dot, and not a Windows device name.
bool safePart(std::string_view part)
{
    if (part.empty() || part.front() == '.' || part.back() == '.' ||
        part.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") != std::string_view::npos)
        return false;
    const std::string stem = scan::asciiLower(part.substr(0, part.find('.')));
    static constexpr std::array<std::string_view, 4> kDevices{"con", "prn", "aux", "nul"};
    const bool numbered = stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) && stem[3] >= '0' && stem[3] <= '9';
    return !numbered && std::ranges::find(kDevices, stem) == kDevices.end();
}

std::expected<std::vector<fs::path>, std::string> listFiles(const fs::path& root)
{
    std::error_code ec;
    std::vector<fs::path> files;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        const auto state = it->symlink_status(ec);
        if (ec) break;
        if (!fs::is_directory(state)) files.push_back(it->path());
        else if (it->path().filename().string().starts_with(".")) {
            it.disable_recursion_pending();
            files.push_back(it->path());
        }
    }
    if (ec) return std::unexpected(std::format("cannot list {}: {}", root.string(), ec.message()));
    std::sort(files.begin(), files.end());
    return files;
}

bool within(std::string_view file, std::string_view scope)
{
    return scope.empty() || (file.starts_with(scope) && file.size() > scope.size() && file[scope.size()] == '/');
}

std::expected<sub0platform::FileLock, std::string> lease(const fs::path& path)
{
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (ec) return std::unexpected(std::format("cannot create lock directory: {}", ec.message()));
    auto lock = sub0platform::FileLock::tryExclusive(path);
    if (!lock) return std::unexpected(std::format("cannot lock {}", path.string()));
    if (!*lock) return std::unexpected(std::format("another writer holds {}", path.string()));
    return std::move(**lock);
}

fs::path writerLock(const fs::path& root, const fs::path& file)
{
    auto path = root / kScopeMetadata / "writers" / file;
    path += ".lock";
    return path;
}

std::expected<void, std::string> checkScopePath(const fs::path& root, std::string_view scope)
{
    if (!validScopeName(scope)) return std::unexpected(std::format("'{}' is not a scope name", scope));
    fs::path path = root;
    for (const auto& part : fs::path(scope)) {
        path /= part;
        std::error_code ec;
        const auto state = fs::symlink_status(path, ec);
        if (ec == std::errc::no_such_file_or_directory) return {};
        if (ec || !fs::is_directory(state))
            return std::unexpected(std::format("{} is not a scope directory", path.string()));
    }
    return {};
}

std::expected<bool, std::string> scopeClosed(const fs::path& root, std::string_view scope)
{
    if (!validScopeName(scope)) return std::unexpected("invalid scope name");
    for (std::string ancestor(scope); !ancestor.empty(); ancestor = parentScope(ancestor)) {
        std::error_code ec;
        const auto marker = root / kScopeMetadata / "closed" / ancestor / ".closed";
        if (fs::exists(marker, ec)) return true;
        if (ec) return std::unexpected(std::format("cannot inspect {}: {}", marker.string(), ec.message()));
    }
    return false;
}

std::expected<ScopeContents, std::string> readRoot(const fs::path& root, std::string_view scope)
{
    ScopeContents out;
    auto files = listFiles(root);
    if (!files) return std::unexpected(files.error());
    for (const fs::path& file : *files) {
        const std::string name = portablePath(file.lexically_relative(root));
        const bool goes = within(name, scope);
        if (file.extension() != ".ndjson") {
            if (goes) return std::unexpected(std::format("{} is not a segment: the scope is not removed", name));
            continue;
        }
        std::error_code statusError;
        if (!fs::is_regular_file(fs::symlink_status(file, statusError)) || statusError)
            return std::unexpected(std::format("{} is not a regular segment", name));
        auto log = FileLog::read(file);
        if (!log) return std::unexpected(std::format("{}: {}", name, log.error()));
        std::vector<Event> events = log->since(0);
        if (events.size() != log->size()) return std::unexpected(std::format("{} could not be read whole", name));
        for (const Event& e : events) out.head = std::max(out.head, e.lamport);
        if (!goes) {
            out.others.insert(out.others.end(), std::make_move_iterator(events.begin()), std::make_move_iterator(events.end()));
            continue;
        }
        const std::string at = portablePath(file.parent_path().lexically_relative(root));
        if (log->header().scope != at) return std::unexpected(std::format("{} states scope '{}', not '{}'", name, log->header().scope, at));
        std::error_code sizeError;
        const std::uintmax_t bytes = fs::file_size(file, sizeError);
        if (sizeError) return std::unexpected(std::format("{}: {}", name, sizeError.message()));
        out.segments.push_back({name, at, log->header().sealed, static_cast<std::uint64_t>(bytes), std::move(events)});
    }
    return out;
}

}  // namespace

bool validScopeName(std::string_view scope)
{
    for (std::size_t start = 0;;) {
        const std::size_t slash = scope.find('/', start);
        if (!safePart(scope.substr(start, slash == std::string_view::npos ? std::string_view::npos : slash - start))) return false;
        if (slash == std::string_view::npos) return true;
        start = slash + 1;
    }
}

std::expected<bool, std::string> hasScopeRoot(const fs::path& directory)
{
    std::error_code ec;
    const auto absolute = fs::absolute(directory.empty() ? fs::path(".") : directory, ec);
    if (ec) return std::unexpected(std::format("cannot resolve {}: {}", directory.string(), ec.message()));
    auto dir = fs::weakly_canonical(absolute, ec);
    if (ec) return std::unexpected(std::format("cannot resolve {}: {}", directory.string(), ec.message()));
    while (!dir.empty()) {
        const auto marker = dir / kScopeMetadata;
        if (fs::exists(marker, ec)) return true;
        if (ec) return std::unexpected(std::format("cannot inspect {}: {}", marker.string(), ec.message()));
        const auto parent = dir.parent_path();
        if (parent == dir) break;
        dir = parent;
    }
    return false;
}

std::expected<ScopeAccess, std::string> ScopeAccess::lock(const fs::path& root, bool create)
{
    std::error_code ec;
    const auto absolute = fs::absolute(root, ec);
    if (ec) return std::unexpected(std::format("cannot resolve {}: {}", root.string(), ec.message()));
    const auto directory = fs::weakly_canonical(absolute, ec);
    if (ec) return std::unexpected(std::format("cannot resolve {}: {}", root.string(), ec.message()));
    auto enclosing = hasScopeRoot(directory.parent_path());
    if (!enclosing) return std::unexpected(enclosing.error());
    if (*enclosing && directory.parent_path() != directory) return std::unexpected("scope roots cannot be nested");
    if (create) fs::create_directories(directory, ec);
    if (ec || !fs::is_directory(directory, ec)) return std::unexpected(std::format("{} is not a scope root", root.string()));
    // Locks, markers and segments being sealed are written here, so a root that came with a link in it would have them written elsewhere.
    if (const auto link = linkIn(directory / kScopeMetadata)) return std::unexpected(std::format("{} is a link: remove it", link->string()));
    auto held = lease(directory / kScopeMetadata / "admission.lock");
    if (!held) return std::unexpected(held.error());
    return ScopeAccess(directory, std::move(*held));
}

std::expected<FileLog, std::string> ScopeAccess::openWriter(std::string_view scope, std::string_view writer, FileLogHeader header) const
{
    if (!safePart(writer)) return std::unexpected(std::format("'{}' cannot name a segment", writer));
    if (auto ok = checkScopePath(root_, scope); !ok) return std::unexpected(ok.error());
    auto barrier = closed(scope);
    if (!barrier) return std::unexpected(barrier.error());
    if (*barrier) return std::unexpected(std::format("scope '{}' is closed", scope));
    const auto relative = fs::path(scope) / (std::string(writer) + ".ndjson");
    std::error_code ec;
    const auto status = fs::symlink_status(root_ / relative, ec);
    if ((ec && ec != std::errc::no_such_file_or_directory) || (fs::exists(status) && !fs::is_regular_file(status)))
        return std::unexpected(std::format("{} is not a regular segment", portablePath(relative)));
    auto held = lease(writerLock(root_, relative));
    if (!held) return std::unexpected(held.error());
    header.scope = scope;
    auto log = FileLog::openImpl(root_ / relative, std::move(header), scope);
    if (log) log->lease_ = std::move(*held);
    return log;
}

std::expected<std::vector<sub0platform::FileLock>, std::string> ScopeAccess::holdWriters(std::string_view scope) const
{
    auto files = listFiles(root_);
    if (!files) return std::unexpected(files.error());
    std::vector<sub0platform::FileLock> locks;
    for (const auto& file : *files) {
        const auto path = file.lexically_relative(root_);
        if (file.extension() != ".ndjson" || !within(portablePath(path), scope)) continue;
        auto held = lease(writerLock(root_, path));
        if (!held) return std::unexpected(held.error());
        locks.push_back(std::move(*held));
    }
    return locks;
}

std::expected<bool, std::string> ScopeAccess::closed(std::string_view scope) const
{
    return scopeClosed(root_, scope);
}

std::expected<void, std::string> ScopeAccess::close(std::string_view scope) const
{
    if (auto ok = checkScopePath(root_, scope); !ok) return ok;
    std::error_code ec;
    const auto marker = root_ / kScopeMetadata / "closed" / scope / ".closed";
    fs::create_directories(marker, ec);
    if (ec) return std::unexpected(std::format("cannot close scope '{}': {}", scope, ec.message()));
    return {};
}

std::expected<ScopeContents, std::string> readScope(const fs::path& root, std::string_view scope)
{
    if (auto ok = checkScopePath(root, scope); !ok) return std::unexpected(ok.error());
    if (parentScope(scope).empty()) return std::unexpected("a root scope is not removed: there is no parent to record it");
    std::error_code ec;
    if (!fs::is_directory(root / scope, ec)) return std::unexpected(std::format("no scope '{}'", scope));
    return readRoot(root, scope);
}

std::expected<LiveScopeEvents::Inventory, std::string> LiveScopeEvents::inventory() const
{
    const auto files = listFiles(root_);
    if (!files) return std::unexpected(files.error());
    Inventory result;
    for (const auto& file : *files) {
        if (file.extension() != ".ndjson") continue;
        std::error_code ec;
        const auto state = fs::symlink_status(file, ec);
        if (ec || !fs::is_regular_file(state)) return std::unexpected("the managed root contains a non-regular segment");
        const auto modified = fs::last_write_time(file, ec);
        if (ec) return std::unexpected("cannot inspect segment modification time");
        const auto size = fs::file_size(file, ec);
        if (ec) return std::unexpected("cannot inspect segment length");
        result.emplace(file.lexically_relative(root_), Stamp{size, modified});
    }
    return result;
}

std::expected<std::optional<std::vector<Event>>, std::string> LiveScopeEvents::refresh()
{
    std::error_code ec;
    if (!fs::is_directory(fs::symlink_status(root_ / kScopeMetadata, ec)) || ec)
        return std::unexpected("the configured directory is not a managed scope root");
    if (previous_) {
        const auto observed = inventory();
        if (!observed) return std::unexpected(observed.error());
        // Reusing an earlier completed cut needs neither a second read nor a writer admission lease.
        if (*previous_ == *observed) return std::nullopt;
    }

    Inventory current;
    std::map<fs::path, std::string> prefixes;
    {
        // Block admission, sealing and removal for the byte capture. Already admitted writers can append.
        auto access = ScopeAccess::lock(root_);
        if (!access) return std::unexpected(access.error());
        auto stamp = inventory();
        if (!stamp) return std::unexpected(stamp.error());
        if (previous_ && *previous_ == *stamp) return std::nullopt;

        bool stable = false;
        for (int attempt = 0; attempt < 3 && !stable; ++attempt) {
            auto next = inventory();
            if (!next) return std::unexpected(next.error());
            stable = *stamp == *next;
            if (!stable) stamp = std::move(next);
        }
        if (!stable) return std::unexpected("the active segments did not reach a stable read cut");
        current = std::move(*stamp);
        for (const auto& [name, file] : current) {
            if (previous_ && previous_->contains(name) && previous_->at(name) == file) continue;
            if (file.bytes > static_cast<std::uintmax_t>(std::numeric_limits<std::streamsize>::max()) || file.bytes > std::string{}.max_size())
                return std::unexpected("segment is too large to read");
            std::ifstream in(root_ / name, std::ios::binary);
            std::string prefix(static_cast<std::size_t>(file.bytes), '\0');
            if (!in.read(prefix.data(), static_cast<std::streamsize>(prefix.size())))
                return std::unexpected("a segment became shorter while taking the cut");
            prefixes.emplace(name, std::move(prefix));
        }
    }

    auto nextSegments = segments_;
    std::erase_if(nextSegments, [&](const auto& segment) { return !current.contains(segment.first); });
    for (const auto& [name, prefix] : prefixes) {
        const std::string scope = portablePath(name.parent_path());
        if (!validScopeName(scope)) return std::unexpected("a segment is outside the managed scope layout");
        auto events = scopedFileLogEvents(prefix, scope, false);
        if (!events) return std::unexpected(events.error());
        for (const auto& event : *events)
            if (event.kind == kSourcePublication && !sourcePublicationId(event, scope))
                return std::unexpected("invalid live source publication scope or sequence");
        nextSegments[name] = std::make_shared<const std::vector<Event>>(std::move(*events));
    }

    std::vector<Event> all;
    std::size_t count = 0;
    for (const auto& [_, records] : nextSegments) count += records->size();
    all.reserve(count);
    for (const auto& [_, records] : nextSegments) all.insert(all.end(), records->begin(), records->end());
    previous_ = std::move(current);
    segments_ = std::move(nextSegments);
    return all;
}

std::vector<Event> LiveScopeEvents::scopedEvents(std::string_view scope) const
{
    std::vector<Event> result;
    for (const auto& [path, records] : segments_)
        if (within(portablePath(path), scope)) result.insert(result.end(), records->begin(), records->end());
    return result;
}

std::expected<RemovalPlan, std::string> planRemoval(const fs::path& root, std::string_view scope, Instant now)
{
    auto read = readScope(root, scope);
    if (!read) return std::unexpected(read.error());
    auto plan = planScopeRemoval(scope, read->segments, read->others, now);
    const auto barrier = scopeClosed(root, scope);
    if (!barrier) return std::unexpected(barrier.error());
    if (!*barrier || !std::ranges::all_of(read->segments, &ScopeSegment::sealed)) plan.refusals.push_back("seal the scope before removing it");
    return plan;
}

std::expected<RemovalPlan, std::string> removeScope(const fs::path& root, std::string_view scope, std::string_view reason, const WriterId& self, Instant now,
                                                    std::string time)
{
    if (!safePart(self.writer)) return std::unexpected(std::format("'{}' cannot name a segment", self.writer));
    if (auto ok = checkScopePath(root, scope); !ok) return std::unexpected(ok.error());
    if (parentScope(scope).empty()) return std::unexpected("a root scope is not removed");
    auto access = ScopeAccess::lock(root);
    if (!access) return std::unexpected(access.error());
    auto held = access->holdWriters();
    if (!held) return std::unexpected(held.error());
    auto read = readScope(root, scope);
    if (!read) return std::unexpected(read.error());
    RemovalPlan plan = planScopeRemoval(scope, read->segments, read->others, now);
    const auto barrier = access->closed(scope);
    if (!barrier) return std::unexpected(barrier.error());
    if (!*barrier || !std::ranges::all_of(read->segments, &ScopeSegment::sealed))
        plan.refusals.push_back("seal the scope before removing it");
    if (!plan.allowed()) return plan;
    // Admission stays locked, so there is no writer between this release and recording/deleting.
    held->clear();
    const std::string parent = parentScope(scope);
    const bool recorded = std::ranges::any_of(read->others, [&](const Event& event) {
        return event.kind == "scope.removed@1" && event.subject == scope;
    });
    if (!recorded) {
        FileLogHeader header;
        header.document = parent;
        header.scope = parent;
        auto log = access->openWriter(parent, self.writer, header);
        if (!log) return std::unexpected(log.error());
        Event record;
        record.kind = "scope.removed@1";
        record.writer = self;
        record.lamport = read->head + 1;
        record.subject = plan.scope;
        record.time = std::move(time);
        record.payload = scopeRemovedPayload(plan, reason);
        log->append(record);
        if (!log->error().empty()) return std::unexpected(log->error());
    }
    std::error_code ec;
    fs::remove_all(root / scope, ec);
    if (ec) return std::unexpected(std::format("recorded, but not all of '{}' could be deleted (run it again): {}", scope, ec.message()));
    return plan;
}

}  // namespace sub0canvas::app
