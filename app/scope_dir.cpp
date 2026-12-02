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

bool safeScope(std::string_view scope)
{
    for (std::size_t start = 0;;) {
        const std::size_t slash = scope.find('/', start);
        if (!safePart(scope.substr(start, slash == std::string_view::npos ? std::string_view::npos : slash - start))) return false;
        if (slash == std::string_view::npos) return true;
        start = slash + 1;
    }
}

struct Read
{
    std::vector<ScopeSegment> removed;
    std::vector<Event> kept;
    std::uint64_t head = 0;   ///< the highest lamport value seen anywhere
};

std::expected<Read, std::string> readRoot(const fs::path& root, std::string_view scope)
{
    Read out;
    const std::string inside = std::string{scope} + "/";
    std::error_code ec;
    std::vector<fs::path> files;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_directory() && it->path().filename().string().starts_with(".")) { it.disable_recursion_pending(); continue; }
        if (!it->is_directory()) files.push_back(it->path());
    }
    if (ec) return std::unexpected(std::format("cannot list {}: {}", root.string(), ec.message()));
    std::sort(files.begin(), files.end());
    for (const fs::path& file : files) {
        const std::string name = file.lexically_relative(root).generic_string();
        const bool goes = name.starts_with(inside);
        if (file.extension() != ".ndjson") {
            if (goes) return std::unexpected(std::format("{} is not a segment: the scope is not removed", name));
            continue;
        }
        auto log = FileLog::read(file);
        if (!log) return std::unexpected(std::format("{}: {}", name, log.error()));
        std::vector<Event> events = log->since(0);
        if (events.size() != log->size()) return std::unexpected(std::format("{} could not be read whole", name));
        for (const Event& e : events) out.head = std::max(out.head, e.lamport);
        if (!goes) {
            out.kept.insert(out.kept.end(), std::make_move_iterator(events.begin()), std::make_move_iterator(events.end()));
            continue;
        }
        const std::string at = file.parent_path().lexically_relative(root).generic_string();
        if (log->header().scope != at) return std::unexpected(std::format("{} states scope '{}', not '{}'", name, log->header().scope, at));
        std::error_code sizeError;
        const std::uintmax_t bytes = fs::file_size(file, sizeError);
        if (sizeError) return std::unexpected(std::format("{}: {}", name, sizeError.message()));
        out.removed.push_back({name, at, log->header().sealed, static_cast<std::uint64_t>(bytes), std::move(events)});
    }
    return out;
}

std::expected<Read, std::string> readFor(const fs::path& root, std::string_view scope)
{
    if (!safeScope(scope)) return std::unexpected(std::format("'{}' is not a scope name", scope));
    if (parentScope(scope).empty()) return std::unexpected("a root scope is not removed: there is no parent to record it");
    std::error_code ec;
    if (!fs::is_directory(root / scope, ec)) return std::unexpected(std::format("no scope '{}'", scope));
    return readRoot(root, scope);
}

}  // namespace

std::expected<RemovalPlan, std::string> planRemoval(const fs::path& root, std::string_view scope, Instant now)
{
    auto read = readFor(root, scope);
    if (!read) return std::unexpected(read.error());
    return planScopeRemoval(scope, read->removed, read->kept, now);
}

std::expected<RemovalPlan, std::string> removeScope(const fs::path& root, std::string_view scope, std::string_view reason, const WriterId& self, Instant now,
                                                    std::string time)
{
    if (!safePart(self.writer)) return std::unexpected(std::format("'{}' cannot name a segment", self.writer));
    auto read = readFor(root, scope);
    if (!read) return std::unexpected(read.error());
    RemovalPlan plan = planScopeRemoval(scope, read->removed, read->kept, now);
    if (!plan.allowed()) return plan;
    const std::string parent = parentScope(scope);
    {
        FileLogHeader header;
        header.document = parent;
        header.scope = parent;
        auto log = FileLog::open(root / parent / (self.writer + ".ndjson"), header);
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
