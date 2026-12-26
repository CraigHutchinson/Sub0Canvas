#include "sub0canvas/hunks.hpp"

#include <algorithm>
#include <charconv>
#include <optional>
#include <unordered_map>

namespace sub0canvas {

namespace {

/// Reads "start[,len]" at `s`, advancing it; the length defaults to 1 as git writes it.
bool readRange(std::string_view& s, int& start, int& len)
{
    auto number = [&](int& out) {
        const auto r = std::from_chars(s.data(), s.data() + s.size(), out);
        if (r.ec != std::errc{} || out < 0) return false;
        s.remove_prefix(static_cast<std::size_t>(r.ptr - s.data()));
        return true;
    };
    if (!number(start)) return false;
    len = 1;
    if (!s.empty() && s.front() == ',') {
        s.remove_prefix(1);
        if (!number(len)) return false;
    }
    return true;
}

/// The path git wrote in double quotes at the front of `s`, escapes undone as C writes them, taken off `s`; nullopt when it is not closed or not so written.
std::optional<std::string> unquoted(std::string_view& s)
{
    if (!s.starts_with('"')) return std::nullopt;
    constexpr std::string_view kEscapes = "abfnrtv\"\\", kBytes = "\a\b\f\n\r\t\v\"\\";
    std::string out;
    for (std::size_t i = 1; i < s.size(); ++i) {
        if (s[i] == '"') {
            s.remove_prefix(i + 1);
            return out;
        }
        if (s[i] != '\\') {
            out += s[i];
            continue;
        }
        if (++i == s.size()) break;
        if (const auto known = kEscapes.find(s[i]); known != std::string_view::npos) out += kBytes[known];
        else {   // three octal digits: a byte
            int byte = 0;
            if (i + 3 > s.size()) return std::nullopt;
            for (const char digit : s.substr(i, 3)) {
                if (digit < '0' || digit > '7') return std::nullopt;
                byte = byte * 8 + (digit - '0');
            }
            out += static_cast<char>(byte);
            i += 2;
        }
    }
    return std::nullopt;
}

/// The path of a `diff --git a/P b/P` header's rest; the two are equal (no renames). Empty for any other shape.
std::string headerPath(std::string_view rest)
{
    if (rest.starts_with('"')) {
        const auto a = unquoted(rest);
        if (!a || !a->starts_with("a/") || !rest.starts_with(' ')) return {};
        rest.remove_prefix(1);
        const auto b = unquoted(rest);
        return b && rest.empty() && b->starts_with("b/") && b->substr(2) == a->substr(2) ? a->substr(2) : std::string{};
    }
    // P is the half left after the two prefixes and the separator.
    if (!rest.starts_with("a/") || rest.size() < 7 || (rest.size() - 5) % 2 != 0) return {};
    const std::string_view path = rest.substr(2, (rest.size() - 5) / 2);
    return rest.substr(2 + path.size()) == std::string{" b/"}.append(path) ? std::string{path} : std::string{};
}

std::optional<DiffHunk> parseHeader(std::string_view line)
{
    if (!line.starts_with("@@ -")) return std::nullopt;
    line.remove_prefix(4);
    DiffHunk h;
    if (!readRange(line, h.oldStart, h.oldLen) || !line.starts_with(" +")) return std::nullopt;
    line.remove_prefix(2);
    if (!readRange(line, h.newStart, h.newLen)) return std::nullopt;
    return h;
}

/// The span of one side of a hunk inside a block, relative to it; nullopt when that side does not touch the block.
struct Side { int start = 0, len = 0; };

std::optional<Side> clip(int start, int len, const BlockSpan& b)
{
    if (len > 0) {
        const int from = std::max(start, b.first);
        if (from > b.last) return std::nullopt;
        const int to = len - 1 > b.last - start ? b.last : start + len - 1;
        if (from > to) return std::nullopt;
        return Side{from - b.first + 1, to - from + 1};
    }
    if (start >= b.first && start < b.last) return Side{start - b.first + 1, 0};   // between two lines of the block
    return std::nullopt;
}

int relativePoint(int start, const BlockSpan& b) { return std::clamp(start - b.first + 1, 0, b.last - b.first + 1); }

}  // namespace

std::map<std::string, std::vector<DiffHunk>> parseHunks(std::string_view patch)
{
    std::map<std::string, std::vector<DiffHunk>> out;
    std::vector<DiffHunk>* current = nullptr;
    for (std::size_t at = 0; at < patch.size();) {
        auto eol = patch.find('\n', at);
        if (eol == std::string_view::npos) eol = patch.size();
        std::string_view line = patch.substr(at, eol - at);
        at = eol + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.starts_with("diff --git ")) {
            const std::string path = headerPath(line.substr(11));
            current = path.empty() ? nullptr : &out[path];
        } else if (current != nullptr && line.starts_with("@@ ")) {
            if (const auto h = parseHeader(line)) current->push_back(*h);
        }
    }
    return out;
}

HunkMapping mapHunks(const std::vector<DiffHunk>& hunks, const std::vector<BlockSpan>& before, const std::vector<BlockSpan>& after,
                     const std::set<std::string>* reported)
{
    HunkMapping out;
    out.total = hunks.size();
    std::unordered_map<std::string_view, const BlockSpan*> old;
    for (const BlockSpan& b : before) old.emplace(b.id, &b);
    for (const DiffHunk& h : hunks) {
        bool placed = false, shown = false;
        for (const BlockSpan& now : after) {
            const auto was = old.find(now.id);
            if (was == old.end()) continue;
            const BlockSpan& then = *was->second;
            const auto o = clip(h.oldStart, h.oldLen, then), n = clip(h.newStart, h.newLen, now);
            if (!o && !n) continue;
            placed = true;
            if (reported != nullptr && !reported->contains(now.id)) continue;
            // A side that does not touch the block inside it still reports where the change sits, as a zero-length point.
            const HunkSpan span{o ? o->start : relativePoint(h.oldStart, then), o ? o->len : 0, n ? n->start : relativePoint(h.newStart, now), n ? n->len : 0};
            out.byBlock[now.id].push_back(span);
            shown = true;
        }
        if (!placed) ++out.outside;
        else if (!shown) ++out.unshown;
    }
    return out;
}

}  // namespace sub0canvas
