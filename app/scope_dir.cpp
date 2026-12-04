#include "scope_dir.hpp"

#include "file_log.hpp"

#include <algorithm>
#include <format>
#include <system_error>
#include <vector>

namespace sub0canvas::app {

namespace {

namespace fs = std::filesystem;

/// A part of a scope name, or a writer id used as a file name: letters, digits, `-`, `_`, `.`, and not starting with a dot.
bool safePart(std::string_view part)
{
    return !part.empty() && part.front() != '.' &&
           part.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") == std::string_view::npos;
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
        const std::string name = file.lexically_relative(root).generic_string();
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
        const std::string at = file.parent_path().lexically_relative(root).generic_string();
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
        return std::unexpected(std::format("{} is not a regular segment", relative.generic_string()));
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
        if (file.extension() != ".ndjson" || !within(path.generic_string(), scope)) continue;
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
