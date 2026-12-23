#include "worktree_write.hpp"

#include "file_log.hpp"
#include "filesystem_source.hpp"
#include "git_source.hpp"
#include "json_util.hpp"
#include "scan.hpp"

#include "sub0canvas/blocks.hpp"
#include "sub0canvas/canvas_events.hpp"
#include "sub0canvas/content_id.hpp"
#include "sub0canvas/outline.hpp"

#include <sub0platform/file.hpp>
#include <sub0platform/process.hpp>

#include <simdjson.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <cstdint>
#include <format>
#include <map>
#include <set>
#include <thread>

namespace sub0canvas::app {
namespace {

namespace fs = std::filesystem;

constexpr std::string_view kTemporary = ".sub0canvas-";
constexpr std::string_view kBookFolder = ".sub0canvas-lock";
constexpr std::string_view kCursorItem = "cursor/";
constexpr std::uint64_t kCompactAfter = 512;   ///< events past which the book is rewritten with what is still live

bool holds(const fs::path& file, std::string_view textId)
{
    const auto text = sub0platform::readFile(file);
    return text && contentId(*text) == textId;
}

/// A new file beside `file`, under a name nothing holds, with `text` on the device; nullopt when none could be made. A name already there is never written to: it
/// may be a second name of a file (a creation that ended between its link and its removal).
std::optional<fs::path> writeTemporary(const fs::path& file, std::string_view text)
{
    std::error_code error;
    fs::path temporary;
    for (int n = 0;; ++n) {
        temporary = file;
        temporary += std::format("{}{}.tmp", kTemporary, n);
        if (!fs::exists(fs::symlink_status(temporary, error))) break;
        if (n == 100) return std::nullopt;
    }
    bool onDevice = false;
    if (sub0platform::writeFile(temporary, text)) {
        auto flush = sub0platform::AppendFile::open(temporary);
        onDevice = flush && flush->sync();
    }   // closed here: Windows renames no file that is still open
    if (onDevice) return temporary;
    fs::remove(temporary, error);
    return std::nullopt;
}

/// Whether a path part is git's own folder or the claim book's, under any name a filesystem gives it: Windows takes `.git.`, `.git ` and `.git::$DATA` for
/// `.git`, and answers to its short name.
bool reservedName(const fs::path& part)
{
    std::string name = part.generic_string();
    for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    name.resize(std::min(name.find(':'), name.size()));
    while (name.ends_with('.') || name.ends_with(' ')) name.pop_back();
    const auto shortOf = [&](std::string_view stem) {
        return name.size() > stem.size() && name.starts_with(stem) && std::string_view(name).substr(stem.size()).find_first_not_of("0123456789") == std::string_view::npos;
    };
    return name == ".git" || name == kBookFolder || shortOf("git~") || shortOf("sub0ca~");
}

}  // namespace

bool writableUnder(const fs::path& top, const fs::path& file)
{
    std::error_code error;
    const fs::path at = fs::weakly_canonical(top, error);
    if (error) return false;
    const fs::path to = fs::weakly_canonical(file, error);
    if (error) return false;
    const fs::path within = to.lexically_relative(at);
    if (within.empty() || within == "." || *within.begin() == "..") return false;
    return std::ranges::none_of(within, reservedName);
}

Wrote replaceFile(const fs::path& file, std::string_view base, std::string_view text)
{
    std::error_code error;
    const auto status = fs::status(file, error);
    if (error) return Wrote::moved;
    const auto temporary = writeTemporary(file, text);
    if (!temporary) return Wrote::failed;
    Wrote wrote = Wrote::failed;
    fs::permissions(*temporary, status.permissions(), error);
    if (!holds(file, base)) wrote = Wrote::moved;
    else {
        fs::rename(*temporary, file, error);
        if (!error) return Wrote::yes;
    }
    fs::remove(*temporary, error);
    return wrote;
}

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

// ---- publication ------------------------------------------------------------------------------------------------------------------------------------------

namespace {

/// Creates `file` with `text`, only where nothing is: a link of a finished temporary file fails when the name is taken.
bool createFile(const fs::path& file, std::string_view text)
{
    std::error_code error;
    fs::create_directories(file.parent_path(), error);
    const auto temporary = writeTemporary(file, text);
    if (!temporary) return false;
    fs::create_hard_link(*temporary, file, error);
    const bool made = !error;
    fs::remove(*temporary, error);
    return made;
}

}  // namespace

std::optional<std::string> staleness(const FileWrite& write)
{
    std::error_code error;
    const std::string name = write.file.filename().string();
    if (write.base.empty()) {
        if (!fs::exists(fs::symlink_status(write.file, error))) return std::nullopt;
        return name + " exists: it is not created over";
    }
    if (holds(write.file, write.base)) return std::nullopt;
    return name + " changed since it was read; retry";
}

std::expected<void, std::string> publishFiles(const std::vector<FileWrite>& writes, const fs::path& journal)
{
    for (const FileWrite& write : writes)
        if (const auto why = staleness(write)) return std::unexpected(*why);
    const fs::path top = journal.parent_path().parent_path();
    if (writes.size() > 1) {
        json::Writer out;
        out.beginObject().key("writes").beginArray();
        for (const FileWrite& write : writes) {
            std::error_code error;
            const fs::path within = fs::weakly_canonical(write.file, error).lexically_relative(fs::weakly_canonical(top, error));
            if (error || !writableUnder(top, write.file)) return std::unexpected("not a path this publication may write: " + write.file.filename().string());
            const auto name = within.generic_u8string();
            out.beginObject().kv("file", std::string(name.begin(), name.end())).kv("base", write.base).kv("text", write.text).endObject();
        }
        out.endArray().endObject();
        if (!sub0platform::writeFileAtomic(journal, out.view(), true)) return std::unexpected("cannot write the publication journal");
    }
    std::error_code error;
    std::expected<void, std::string> done;
    std::vector<std::string> replacedText;   // what each file written so far held, to put back
    for (std::size_t i = 0; i < writes.size(); ++i) {
        const FileWrite& write = writes[i];
        const std::string name = write.file.filename().string();
        std::string held;
        Wrote wrote = Wrote::failed;
        if (write.base.empty()) wrote = createFile(write.file, write.text) ? Wrote::yes : Wrote::failed;
        else if (auto text = sub0platform::readFile(write.file)) {
            held = std::move(*text);
            wrote = replaceFile(write.file, write.base, write.text);
        }
        if (wrote == Wrote::yes) {
            replacedText.push_back(std::move(held));
            continue;
        }
        bool back = true;
        for (std::size_t j = i; j-- > 0;) {
            const FileWrite& made = writes[j];
            if (!made.base.empty()) back = replaceFile(made.file, contentId(made.text), replacedText[j]) == Wrote::yes && back;
            else back = holds(made.file, contentId(made.text)) && fs::remove(made.file, error) && back;
        }
        const std::string why = wrote == Wrote::moved ? name + " changed since it was read; retry" : "cannot write " + name;
        done = std::unexpected(back ? why : "cannot write " + name + "; some of the files before it are written");
        break;
    }
    if (writes.size() > 1) fs::remove(journal, error);
    return done;
}

void recoverWrites(const fs::path& journal)
{
    const auto text = sub0platform::readFile(journal);
    if (!text) return;
    const fs::path top = journal.parent_path().parent_path();
    std::vector<FileWrite> writes;
    try {
        json::withObject(*text, [&](simdjson::ondemand::object& object) {
            for (auto field : object) {
                if (json::keyOf(field) != "writes") continue;
                for (auto entry : field.value().get_array()) {
                    FileWrite write;
                    std::string name;
                    for (auto member : entry.get_object()) {
                        const std::string_view key = json::keyOf(member);
                        auto value = member.value();
                        if (key == "file") name = json::toString(value);
                        else if (key == "base") write.base = json::toString(value);
                        else if (key == "text") write.text = json::toString(value);
                    }
                    // The journal is a file in the directory, which anyone who can put files there can write: it names only files under the top.
                    const fs::path relative(std::u8string(name.begin(), name.end()));
                    if (name.empty()) continue;
                    write.file = top / relative;   // a whole path stands as it is, and is held to the same
                    if (writableUnder(top, write.file)) writes.push_back(std::move(write));
                }
            }
        });
    } catch (const simdjson::simdjson_error&) {
        writes.clear();   // not one written whole: it was never begun
    }
    for (const FileWrite& write : writes)
        if (!staleness(write)) (void)(write.base.empty() ? createFile(write.file, write.text) : replaceFile(write.file, write.base, write.text) == Wrote::yes);
    std::error_code error;
    fs::remove(journal, error);
}

std::expected<std::vector<std::string>, std::string> materialise(const DocumentSource& source, const std::string& revision, const Scope& scope,
                                                                const fs::path& into)
{
    const Listing listing = source.list(revision, scope);
    if (!listing.known) return std::unexpected("the tree to write out is not available");
    std::vector<FileRef> refs;
    for (const auto& path : listing.paths) refs.push_back({revision, path});
    const auto texts = source.read(refs);
    std::vector<FileWrite> writes;
    std::vector<std::string> paths;
    for (std::size_t i = 0; i < refs.size(); ++i) {
        const std::string& path = refs[i].path;
        const fs::path relative(std::u8string(path.begin(), path.end()));
        if (path.empty() || relative.is_absolute() || std::ranges::contains(relative, fs::path(".."))) return std::unexpected("not a path inside the folder: " + path);
        if (i >= texts.size() || texts[i].presence != Presence::present) return std::unexpected("cannot read " + path);
        const fs::path file = into / relative;
        if (!writableUnder(into, file)) return std::unexpected("not a path inside the folder: " + path);
        std::error_code error;
        if (fs::exists(fs::symlink_status(file, error))) {
            if (holds(file, contentId(texts[i].text))) continue;
            return std::unexpected(path + " exists with other text: nothing was written");
        }
        writes.push_back({file, {}, texts[i].text});
        paths.push_back(path);
    }
    for (const FileWrite& write : writes)
        if (!createFile(write.file, write.text)) return std::unexpected("cannot create " + write.file.string());
    return paths;
}

// ---- the section edit -------------------------------------------------------------------------------------------------------------------------------------

namespace {

constexpr std::size_t kMaxSectionBytes = 256 * 1024;       ///< a section is named in a file no larger than a fold request takes
constexpr std::size_t kMaxPythonBytes = 8 * 1024 * 1024;   ///< Python's sections are named in any source the tools read

/// The largest text of `path` a section is named in.
std::size_t sectionLimit(const std::string& path) { return defaultLanguages().detect(path) == "python" ? kMaxPythonBytes : kMaxSectionBytes; }

/// A heading may carry a signature or markup ("name(args)", "`name`"): its leading identifier.
std::string_view leadingIdentifier(std::string_view name)
{
    const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    std::size_t from = 0;
    while (from < name.size() && (name[from] == '`' || name[from] == '*' || name[from] == '_' || name[from] == ' ') &&
           !(name[from] == '_' && from + 1 < name.size() && word(name[from + 1])))
        ++from;
    if (from == name.size() || !(std::isalpha(static_cast<unsigned char>(name[from])) || name[from] == '_')) return {};
    std::size_t to = from;
    while (to < name.size() && (word(name[to]) || std::string_view(".:/-").contains(name[to]))) ++to;
    return name.substr(from, to - from);
}

std::string replaced(std::string text, std::string_view from, std::string_view to)
{
    for (auto at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) text.replace(at, from.size(), to);
    return text;
}

std::expected<const FoldScope*, std::string> scopeOf(const FoldStructure& structure, const std::string& path, std::string_view target)
{
    std::string address(target);
    if (structure.language == "c" || structure.language == "cpp") address = replaced(address, "::", "/");
    else if (structure.language == "python") address = replaced(address, ".", "/");
    std::vector<const FoldScope*> found;
    const auto take = [&](auto matches) {
        if (!found.empty()) return;
        for (const auto& scope : structure.scopes)
            if (scope.kind != "boilerplate" && matches(scope)) found.push_back(&scope);
    };
    take([&](const FoldScope& s) { return s.target == address; });
    // Python's nested definitions and module names are listed for reading; an unqualified name means a function, a class or a method.
    const auto named = [&](const FoldScope& s) { return structure.language != "python" || s.kind != "declaration"; };
    take([&](const FoldScope& s) { return named(s) && (s.name == target || s.target.ends_with("/" + address)); });
    take([&](const FoldScope& s) { return leadingIdentifier(s.name) == target; });
    if (found.size() == 1) return found.front();
    std::string names;
    std::size_t listed = 0;
    for (const auto& scope : structure.scopes) {
        if (scope.kind == "boilerplate" || (!found.empty() && !std::ranges::contains(found, &scope))) continue;
        if (++listed > 40) { names += ", ..."; break; }
        names += (names.empty() ? "" : ", ") + scope.target;
    }
    if (found.empty()) return std::unexpected(std::format("Target '{}' not found in {}. Available: {}", target, path, names.empty() ? "(none)" : names));
    return std::unexpected(std::format("Ambiguous target '{}' in {}: {}", target, path, names));
}

std::expected<FoldStructure, std::string> structureFor(const std::string& path, std::string_view text)
{
    if (text.size() > sectionLimit(path))
        return std::unexpected(std::format("Section resolution accepts up to {} KiB of source in {}", sectionLimit(path) / 1024, path));
    auto structure = foldStructure(path, text);
    if (structure.language == "python")
        for (std::size_t i = 0; i < text.size(); ++i)
            if (text[i] == '\r' && (i + 1 == text.size() || text[i + 1] != '\n'))
                return std::unexpected("Python section resolution requires LF or CRLF line endings");
    return structure;
}

/// The lines of the target, verified as whole ones in a file that reads.
std::expected<std::pair<int, int>, std::string> linesOf(const FoldStructure& structure, const std::string& path, std::string_view target)
{
    if (structure.partial) return std::unexpected(std::format("{} does not parse whole, so no section of it is certain", path));
    const auto scope = scopeOf(structure, path, target);
    if (!scope) return std::unexpected(scope.error());
    if (!(*scope)->wholeLines) return std::unexpected(std::format("Cannot verify that {}#{} occupies complete source lines", path, target));
    return std::pair{(*scope)->first, (*scope)->last};
}

/// Every line that holds text, indented by `indent`.
std::string indented(std::string_view content, std::string_view indent)
{
    std::string out;
    for (std::size_t from = 0; from < content.size();) {
        const auto newline = content.find('\n', from);
        const auto end = newline == std::string_view::npos ? content.size() : newline + 1;
        const auto line = content.substr(from, end - from);
        if (line.find_first_not_of(" \t\r\n") != std::string_view::npos) out += indent;
        out += line;
        from = end;
    }
    return out;
}

/// Whether every line of `text` wrapped in escaped triple quotes stands where a docstring does: first in the file or after a line that opens a block.
bool escapedDocstring(std::string_view text)
{
    constexpr std::string_view kEscaped = "\\\"\\\"\\\"";
    bool opens = true;
    for (const auto line : scan::splitViews(text)) {
        const auto from = line.find_first_not_of(" \t");
        if (from == std::string_view::npos) continue;
        std::string_view bare = line.substr(from, line.find_last_not_of(" \t\r") - from + 1);
        if (bare.starts_with(kEscaped) && !opens) return false;
        opens = bare.ends_with(':') || (opens && bare.starts_with('#'));
    }
    return true;
}

std::expected<std::string, std::string> spliced(const std::string& path, const std::string& text, int from, int to, const std::string& content, bool ensureNewline)
{
    const auto count = static_cast<int>(scan::splitViews(text).size());
    Canvas canvas;
    canvas.addFile(path, text);
    auto plan = planEdit(canvas, path, contentId(text), {TextChange{TextChange::Kind::replaceLines, from, to, {}, content}}, "agent");
    if (!plan) {
        if (plan.error().message == "the changes leave the text as it is") return text;
        return std::unexpected(plan.error().message);
    }
    std::string after = std::move(plan->after);
    // A change that reaches the end decides how the file ends: with a newline when asked for, or when either side had one.
    if (to >= count && !after.empty() && !after.ends_with('\n') && (ensureNewline || content.ends_with('\n') || text.ends_with('\n')))
        after += text.contains("\r\n") ? "\r\n" : "\n";
    return after;
}

}  // namespace

std::expected<std::pair<int, int>, std::string> targetLines(const std::string& path, std::string_view text, std::string_view target)
{
    const auto structure = structureFor(path, text);
    if (!structure) return std::unexpected(structure.error());
    return linesOf(*structure, path, target);
}

namespace {
/// What CPython says of `text`: empty when it parses, the line and message when not; nullopt when there is no interpreter to ask.
std::optional<std::string> pythonRefusal(std::string_view text)
{
    static constexpr std::string_view kParse =
        "import ast,sys\n"
        "try: ast.parse(sys.stdin.buffer.read())\n"
        "except SyntaxError as e: print(f'(line {e.lineno}): {e.msg}'); sys.exit(3)\n"
        "except ValueError as e: print(f': {e}'); sys.exit(3)\n";
    const char* named = std::getenv("SUB0CANVAS_PYTHON");
    sub0platform::ProcessSpec spec;
    spec.argv = {named && *named ? named : "python3", "-I", "-W", "ignore", "-c", std::string(kParse)};
    spec.stdinFrom = std::string(text);
    const auto ran = sub0platform::runCaptured(spec, {.timeout = std::chrono::seconds{20}, .maxBytes = 64 * 1024});
    if (!ran || !ran->status.exited() || (ran->status.code != 0 && ran->status.code != 3)) return std::nullopt;
    if (ran->status.code == 0) return std::string{};
    auto said = ran->output;
    while (!said.empty() && (said.back() == '\n' || said.back() == '\r')) said.pop_back();
    return said;
}
}  // namespace

std::optional<std::string> syntaxRefusal(const std::string& path, std::string_view before, std::string_view after)
{
    const auto refused = [&](std::string_view why) { return std::format("SyntaxError in replacement for {}{}; file unchanged", path, why); };
    if (defaultLanguages().detect(path, after) == "python")
        if (const auto said = pythonRefusal(after)) return said->empty() ? std::nullopt : std::optional(refused(*said));
    const auto had = syntaxErrorCount(path, before), has = syntaxErrorCount(path, after);
    if (had && has && *has > *had) return refused(": the file would no longer parse");
    return std::nullopt;
}

std::expected<SectionEdited, std::string> editSection(std::string_view source, const SectionEdit& edit)
{
    const std::string text(source);
    const auto lines = scan::splitViews(text);
    const int count = static_cast<int>(lines.size());
    const bool replace = edit.op == "replace";
    const bool aimed = replace || edit.op == "before" || edit.op == "after";
    if (!aimed && edit.op != "front" && edit.op != "back") return std::unexpected("position must be one of: front, back, before, after");

    FoldStructure before;
    if (text.size() <= sectionLimit(edit.path)) before = foldStructure(edit.path, text);
    int from = edit.op == "back" ? count + 1 : 1, to = from - 1;
    std::string content = edit.content;
    if (aimed) {
        const auto structure = structureFor(edit.path, text);
        if (!structure) return std::unexpected(structure.error());
        const auto at = linesOf(*structure, edit.path, edit.target);
        if (!at) return std::unexpected(at.error());
        const auto [first, last] = *at;
        if (replace) {
            from = first;
            to = last;
            std::string_view head = lines[static_cast<std::size_t>(first - 1)];
            if (head.starts_with(scan::kByteOrderMark)) head.remove_prefix(scan::kByteOrderMark.size());
            const auto indent = head.substr(0, std::min(head.find_first_not_of(" \t"), head.size()));
            const auto payload = content.find_first_not_of("\r\n");
            if (!indent.empty() && payload != std::string::npos && content[payload] != ' ' && content[payload] != '\t') content = indented(content, indent);
        } else {
            from = edit.op == "before" ? first : last + 1;
            to = from - 1;
        }
    }

    auto after = spliced(edit.path, text, from, to, content, edit.ensureNewline);
    if (!after) return std::unexpected(after.error());
    SectionEdited out{std::move(*after), from, to, static_cast<int>(scan::splitViews(content).size())};

    if (const auto refusal = syntaxRefusal(edit.path, text, out.text)) {
        // A transport may escape the pair of delimiters of a Python docstring line: recovered when that alone makes the file parse, and only where a docstring
        // stands (the first statement of the module or of a definition).
        constexpr std::string_view kEscaped = "\\\"\\\"\\\"";
        if (before.language == "python" && content.contains(kEscaped) && escapedDocstring(out.text)) {
            auto recovered = spliced(edit.path, text, from, to, replaced(content, kEscaped, "\"\"\""), edit.ensureNewline);
            if (recovered && !syntaxRefusal(edit.path, text, *recovered)) {
                out.text = std::move(*recovered);
                return out;
            }
        }
        return std::unexpected(*refusal);
    }
    return out;
}

// ---- the claim book ---------------------------------------------------------------------------------------------------------------------------------------

namespace {

/// An actor as a writer's name, which may hold no `/` or `:`.
std::string writerName(std::string_view actor)
{
    std::string out;
    for (const char c : actor)
        if (c == '/' || c == ':' || c == '%') out += std::format("%{:02X}", static_cast<unsigned char>(c));
        else out += c;
    return out;
}

std::string actorName(std::string_view writer)
{
    std::string out;
    for (std::size_t i = 0; i < writer.size(); ++i) {
        if (writer[i] != '%' || i + 2 >= writer.size()) { out += writer[i]; continue; }
        unsigned char code = 0;
        const char* at = writer.data() + i + 1;
        if (const auto read = std::from_chars(at, at + 2, code, 16); read.ec != std::errc{} || read.ptr != at + 2) { out += writer[i]; continue; }
        out += static_cast<char>(code);
        i += 2;
    }
    return out;
}

ClaimPolicy bookPolicy()
{
    ClaimPolicy policy = ClaimPolicy::standard();
    policy.modes["write"].defaultTtl = ClaimBook::kTtl;
    return policy;
}

}  // namespace

namespace {

bool committedBook(const fs::path& top)
{
    std::error_code error;
    if (!fs::exists(top / ".git", error)) return false;
    const auto text = top.generic_u8string();
    const auto tracked = runGit(std::string(text.begin(), text.end()), {"ls-files", "-z", "--", std::format(":(icase){}", kBookFolder)});
    return tracked && !tracked->empty();
}

}  // namespace

struct ClaimBook::Open
{
    fs::path folder;
    std::string prefix;
    sub0platform::FileLock lock;
    std::optional<FileLog> log;
    ClaimPolicy policy = bookPolicy();
    std::optional<Store> store;
    std::string writer;
    std::string failed;

    /// The store, writing as `actor`: every earlier event is folded into it.
    Store& as(const std::string& actor)
    {
        const std::string name = writerName(actor);
        if (store && writer == name) return *store;
        StoreOptions options;
        options.writer = {"claim", name};
        if (log) options.sink = &*log;
        (void)registerClaimReducers(options.registry, policy);
        store.emplace(std::move(options));
        if (log) store->replay(*log);
        writer = name;
        return *store;
    }

    [[nodiscard]] std::optional<Claim> own(const std::string& path, const std::string& target, const std::string& actor, Instant now)
    {
        for (const Claim& claim : liveClaims(as(actor), now))
            if (claim.path == path && claim.target == path + "#" + target && claim.holder.writer == writerName(actor)) return claim;
        return std::nullopt;
    }
};

ClaimBook::ClaimBook(std::unique_ptr<Open> open) : open_(std::move(open)) {}
ClaimBook::ClaimBook(ClaimBook&&) noexcept = default;
ClaimBook& ClaimBook::operator=(ClaimBook&&) noexcept = default;

ClaimBook::~ClaimBook()
{
    if (!open_ || !open_->log || !open_->store || open_->log->size() <= kCompactAfter) return;
    // Rewrite with the live claims and each actor's last put of each file. A failure leaves the longer log, which reads the same.
    const Store& store = *open_->store;
    const auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    std::set<std::string> live;
    for (const Claim& claim : liveClaims(store, now)) live.insert(claim.id);
    const auto events = open_->log->since(0);
    std::map<std::string, std::size_t> puts;   // cursor item and path to the latest note's event
    for (std::size_t i = 0; i < events.size(); ++i)
        if (events[i].kind.starts_with("note")) puts[events[i].subject + '\n' + events[i].payload.substr(0, events[i].payload.find("\\\"target\\\""))] = i;
    std::set<std::size_t> kept;
    for (const auto& [key, at] : puts) kept.insert(at);
    const fs::path file = open_->folder / "claims.ndjson", fresh = open_->folder / "claims.ndjson.new";
    std::error_code error;
    fs::remove(fresh, error);
    {
        auto next = FileLog::open(fresh, {"claims", {}, {}});
        if (!next) return;
        for (std::size_t i = 0; i < events.size(); ++i)
            if (live.contains(events[i].subject) || kept.contains(i)) next->append(events[i]);
        if (!next->error().empty()) return;
    }
    if (auto flush = sub0platform::AppendFile::open(fresh); !flush || !flush->sync()) return;   // on the device before it takes the name
    open_->log.reset();
    fs::rename(fresh, file, error);
}

std::expected<ClaimBook, std::string> ClaimBook::open(const fs::path& root, bool write)
{
    auto open = std::make_unique<Open>();
    std::error_code error;
    const fs::path at = fs::weakly_canonical(root, error);
    if (error) return std::unexpected("cannot resolve " + root.string());
    fs::path top = at;
    for (fs::path up = at; up != up.parent_path(); up = up.parent_path())
        if (fs::exists(up / ".git", error)) { top = up; break; }
    if (const auto within = at.lexically_relative(top).generic_u8string(); within != u8".") open->prefix = std::string(within.begin(), within.end()) + "/";
    open->folder = top / kBookFolder;
    const fs::path file = open->folder / "claims.ndjson";
    if (!write && !fs::exists(file, error)) return ClaimBook(std::move(open));
    fs::create_directories(open->folder, error);
    if (error) return std::unexpected("cannot create " + open->folder.string());
    // A link here would take the log, the lock or the journal out of the directory.
    if (const auto link = linkIn(open->folder)) return std::unexpected(link->string() + " is a link: remove it");
    // A book git tracks came with the repository, not from a writer of this clone: its journal is not carried out, its claims hold nothing and name no one.
    if (committedBook(top)) {
        if (!write) return ClaimBook(std::move(open));
        return std::unexpected(open->folder.string() + " is committed in this repository: remove it from git and from disk before editing");
    }
    const fs::path ignored = open->folder / ".gitignore";
    // The book is this directory's own state: git neither lists it nor takes it into a commit, a journal's source text included.
    if (!fs::exists(ignored, error)) (void)sub0platform::writeFile(ignored, "*\n");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{15};
    for (;;) {
        auto taken = sub0platform::FileLock::tryExclusive(open->folder / "claims.lock");
        if (!taken) return std::unexpected("cannot lock the claim log");
        if (*taken) { open->lock = std::move(**taken); break; }
        if (std::chrono::steady_clock::now() >= deadline) return std::unexpected("another writer has held the claim log for 15 s");
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    recoverWrites(open->folder / "publish.json");
    // A log that never got a whole first line holds nothing, and would refuse every writer until someone removed it.
    if (const auto held = sub0platform::readFile(file); held && !held->empty() && !held->contains('\n')) fs::remove(file, error);
    auto log = FileLog::open(file, {"claims", {}, {}});
    if (!log) return std::unexpected(log.error());
    open->log.emplace(std::move(*log));
    return ClaimBook(std::move(open));
}

const std::string& ClaimBook::prefix() const { return open_->prefix; }
fs::path ClaimBook::journal() const { return open_->folder / "publish.json"; }

std::vector<SectionClaim> ClaimBook::claims(Instant now) const
{
    std::vector<SectionClaim> out;
    for (const Claim& claim : liveClaims(open_->as(open_->writer.empty() ? std::string("reader") : actorName(open_->writer)), now)) {
        if (!claim.path.starts_with(open_->prefix) || claim.target.size() <= claim.path.size()) continue;
        out.push_back({claim.path.substr(open_->prefix.size()), claim.target.substr(claim.path.size() + 1), actorName(claim.holder.writer), claim.expires});
    }
    std::ranges::sort(out, {}, [](const SectionClaim& c) { return std::tie(c.path, c.target, c.actor); });
    return out;
}

std::expected<std::optional<SectionClaim>, std::string> ClaimBook::take(const std::string& path, const std::string& target, const std::string& actor,
                                                                      Instant now, Instant ttl)
{
    const std::string file = open_->prefix + path, address = file + "#" + target;
    Store& store = open_->as(actor);
    if (const auto mine = open_->own(file, target, actor, now)) {
        const auto renewed = renewClaim(store, store.writer(), mine->id, ttl, now, open_->policy);
        if (!renewed) return std::unexpected(renewed.error());
        return std::optional<SectionClaim>{};
    }
    const auto taken = takeClaim(store, open_->policy, store.writer(), {TargetKind::block, address, file, "write", ttl}, now);
    if (taken) return std::optional<SectionClaim>{};
    if (taken.error().why != ClaimRefusal::Why::conflict) return std::unexpected(taken.error().message);
    return std::optional<SectionClaim>{{path, target, actorName(taken.error().holder.writer), taken.error().expires}};
}

std::expected<void, std::string> ClaimBook::release(const std::string& path, const std::string& target, const std::string& actor, Instant now)
{
    Store& store = open_->as(actor);
    if (const auto mine = open_->own(open_->prefix + path, target, actor, now)) return releaseClaim(store, store.writer(), mine->id, now);
    return {};
}

std::optional<SectionClaim> ClaimBook::crossed(const std::string& path, std::string_view before, std::string_view after, const std::string& actor,
                                               Instant now) const
{
    if (before == after) return std::nullopt;
    const auto was = scan::splitViews(before), is = scan::splitViews(after);
    std::size_t head = 0, tail = 0;
    while (head < was.size() && head < is.size() && was[head] == is[head]) ++head;
    while (tail < was.size() - head && tail < is.size() - head && was[was.size() - 1 - tail] == is[is.size() - 1 - tail]) ++tail;
    const int from = static_cast<int>(head) + 1, to = static_cast<int>(was.size() - tail);   // `to < from`: lines put in before `from`
    for (const SectionClaim& claim : claims(now)) {
        if (claim.path != path || claim.actor == actor) continue;
        // The claimed section as far as it can be seen: a claim stands even where an edit of it would be refused as uncertain. Where no section of the file can
        // be told (too large, or a text that does not read whole and does not show the target), the claim holds the file.
        const auto structure = structureFor(path, before);
        if (!structure) return claim;
        const auto scope = scopeOf(*structure, path, claim.target);
        if (!scope && structure->partial) return claim;
        if (!scope) continue;
        const int first = (*scope)->first, last = (*scope)->last;
        if (to >= from ? from <= last && to >= first : from > first && from <= last) return claim;
    }
    return std::nullopt;
}

void ClaimBook::note(const LastPut& put)
{
    json::Writer w;
    w.beginObject().kv("path", open_->prefix + put.path).kv("target", put.target).kv("line", put.line).kv("lines", put.lines).kv("sha", put.sha).endObject();
    (void)addNote(open_->as(put.actor), TargetKind::item, std::string(kCursorItem) + writerName(put.actor), w.take());
}

std::optional<LastPut> ClaimBook::lastPut(const std::string& actor, const std::string& path) const
{
    const auto notes = notesOn(open_->as(actor), TargetKind::item, std::string(kCursorItem) + writerName(actor));
    for (auto note = notes.rbegin(); note != notes.rend(); ++note) {
        LastPut put{actor, {}, {}, {}, 0, 0};
        try {
            json::withObject(note->text, [&](simdjson::ondemand::object& object) {
                for (auto field : object) {
                    const std::string_view key = json::keyOf(field);
                    auto value = field.value();
                    if (key == "path") put.path = json::toString(value);
                    else if (key == "target") put.target = json::toString(value);
                    else if (key == "sha") put.sha = json::toString(value);
                    else if (key == "line") put.line = static_cast<int>(value.get_int64());
                    else if (key == "lines") put.lines = static_cast<int>(value.get_int64());
                }
            });
        } catch (const simdjson::simdjson_error&) {
            continue;
        }
        if (!put.path.starts_with(open_->prefix)) continue;
        put.path = put.path.substr(open_->prefix.size());
        if (path.empty() || put.path == path) return put;
    }
    return std::nullopt;
}

std::string ClaimBook::error() const { return open_->log ? open_->log->error() : std::string{}; }

}  // namespace sub0canvas::app
