#include "sub0canvas/edits.hpp"

#include "reply_rows.hpp"
#include "scan.hpp"

#include <algorithm>
#include <cstdlib>
#include <expected>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas {

namespace {

// Drop a leading line-number column ("  12| ") that a worker copied from the numbered view of a draft into a SEARCH block.
std::string stripNumbers(const std::string& block)
{
    std::istringstream in(block);
    std::string out, line;
    bool first = true;
    while (std::getline(in, line)) {
        if (const auto column = scan::numberColumn(line); column != line.npos) line.erase(0, column);
        out += (first ? "" : "\n") + line;
        first = false;
    }
    return out;
}

/// Where a SEARCH text matches when indentation and trailing spaces are ignored: the byte range of the whole lines it covers. `dropped` is the start
/// of the first line that the SEARCH left out (`else `), to be put back on the replacement.
struct LooseMatch { int count = 0; std::size_t from = 0, to = 0; std::string hint, dropped; };

std::string trimmedLine(std::string_view s)
{
    const auto a = s.find_first_not_of(" \t\r");
    if (a == std::string_view::npos) return {};
    const auto b = s.find_last_not_of(" \t\r");
    return std::string{s.substr(a, b - a + 1)};
}

/// The SEARCH lines matched line by line against the file, each compared without its indentation and trailing spaces. `hint` says where the first
/// line occurs when the whole text does not, so a refusal points at what differs.
LooseMatch findLoose(const std::string& text, const std::string& search)
{
    LooseMatch m;
    std::vector<std::string> want;
    {
        std::istringstream in(search);
        for (std::string l; std::getline(in, l);) want.push_back(trimmedLine(l));
    }
    while (!want.empty() && want.back().empty()) want.pop_back();
    while (!want.empty() && want.front().empty()) want.erase(want.begin());
    if (want.empty()) return m;
    std::vector<std::size_t> starts;   // the byte offset where each line of the file begins (and one past the end)
    std::vector<std::string> have;
    for (std::size_t p = 0; p < text.size();) {
        const auto nl = text.find('\n', p);
        const std::size_t end = nl == std::string::npos ? text.size() : nl;
        starts.push_back(p);
        have.push_back(trimmedLine(std::string_view{text}.substr(p, end - p)));
        p = nl == std::string::npos ? text.size() : nl + 1;
    }
    starts.push_back(text.size());
    std::vector<std::size_t> firstAt;
    for (std::size_t i = 0; i + want.size() <= have.size(); ++i) {
        if (have[i] != want[0]) continue;
        firstAt.push_back(i + 1);
        if (std::equal(want.begin(), want.end(), have.begin() + static_cast<std::ptrdiff_t>(i))) {
            if (++m.count == 1) { m.from = starts[i]; m.to = starts[i + want.size()]; }
        }
    }
    if (m.count == 0 && want.size() > 1) {
        // The first line copied without its start (`if (eat('/'))` for `else if (eat('/'))`, the 35B in two runs of three) while the lines after it
        // match: a one-line SEARCH matches such a tail already (a substring), so a longer one does too when exactly one place fits. The start must
        // end at a word boundary.
        int fits = 0;
        for (std::size_t i = 0; i + want.size() <= have.size(); ++i) {
            const std::string& h = have[i];
            if (h.size() <= want[0].size() || h.compare(h.size() - want[0].size(), want[0].size(), want[0]) != 0 || h[h.size() - want[0].size() - 1] != ' ') continue;
            if (!std::equal(want.begin() + 1, want.end(), have.begin() + static_cast<std::ptrdiff_t>(i) + 1)) continue;
            if (++fits == 1) { m.from = starts[i]; m.to = starts[i + want.size()]; m.dropped = h.substr(0, h.size() - want[0].size()); }
        }
        if (fits == 1) { m.count = 1; return m; }
        m.dropped.clear();
    }
    if (m.count == 0 && !firstAt.empty()) {
        m.hint = "; its first line is at line " + std::to_string(firstAt[0]) + (firstAt.size() > 1 ? " (and " + std::to_string(firstAt.size() - 1) + " more place(s))" : std::string{}) +
                 ", but the lines after it differ: copy them exactly as the file has them";
    } else if (m.count == 0) {   // the first line copied short (a dropped `else `, seen from the 35B): name the one line that contains it
        std::size_t found = 0, at = 0;
        for (std::size_t i = 0; i < have.size(); ++i) if (have[i].contains(want[0])) { ++found; at = i; }
        if (found == 1) m.hint = "; line " + std::to_string(at + 1) + " of the file is `" + have[at].substr(0, 120) + "`: copy whole lines exactly as the file has them";
    }
    return m;
}

/// The offset of the newline that ends the line before the first line, at or after `from`, that starts with `marker` once its indentation is ignored
/// (a small model sometimes writes ` =======`); npos when there is none.
std::size_t markerLine(const std::string& body, std::string_view marker, std::size_t from)
{
    for (std::size_t nl = body.find('\n', from); nl != std::string::npos; nl = body.find('\n', nl + 1)) {
        const std::size_t text = body.find_first_not_of(" \t", nl + 1);
        if (text != std::string::npos && std::string_view{body}.substr(text, marker.size()) == marker) return nl;
    }
    return std::string::npos;
}

/// The spaces and tabs a text starts with.
std::string leadingSpace(std::string_view s) { return std::string{s.substr(0, std::min(s.size(), s.find_first_not_of(" \t")))}; }

/// A replacement written at the SEARCH's indentation (`from`), moved to the indentation the matched lines really have (`to`): a SEARCH that matched
/// only once indentation was ignored had its REPLACE written verbatim, moving whole functions sideways (the layered-document A/B on tier 0 bugs-10:
/// 73 of 105 changed lines were re-indentation). Indentations that are not one a prefix of the other (tabs against spaces) leave the text alone.
std::string shiftIndent(const std::string& repl, const std::string& from, const std::string& to)
{
    // Only a replacement written at the SEARCH's indentation moves: one already at another (a SEARCH copied sloppily, the REPLACE right) is kept.
    const std::size_t firstText = repl.find_first_not_of(" \t\r\n");
    if (from == to || firstText == std::string::npos || leadingSpace(std::string_view{repl}.substr(repl.rfind('\n', firstText) + 1)) != from) return repl;
    const bool deeper = to.size() > from.size() && to.compare(0, from.size(), from) == 0;
    const bool shallower = from.size() > to.size() && from.compare(0, to.size(), to) == 0;
    if (!deeper && !shallower) return repl;
    std::string out;
    for (std::size_t p = 0; p < repl.size();) {
        const auto nl = repl.find('\n', p);
        std::string line = repl.substr(p, nl == std::string::npos ? std::string::npos : nl - p + 1);
        p = nl == std::string::npos ? repl.size() : nl + 1;
        if (line.find_first_not_of(" \t\r\n") != std::string::npos) {
            if (deeper) line.insert(0, to.substr(from.size()));
            else line.erase(0, std::min(from.size() - to.size(), leadingSpace(line).size()));
        }
        out += line;
    }
    return out;
}

struct LineEdit { std::size_t from = 0, to = 0; bool insertAfter = false; std::string text; };

// A typed line header uses the same address grammar as the transaction parser.
std::expected<bool, std::string> parseLineSpec(std::string& path, LineEdit& edit)
{
    for (const std::string_view kind : {"LINES", "LINE", "AFTER"}) {
        const std::string field = " " + std::string(kind) + " ";
        const auto at = path.find(field);
        if (at == path.npos) continue;
        auto address = std::string_view(path).substr(at + field.size());
        const auto firstDigit = address.find_first_not_of(" \t");
        if (firstDigit != address.npos) address.remove_prefix(firstDigit);
        int first = 0, last = 0;
        if (!detail::parseEditAddress(kind, address, first, last))
            return std::unexpected("invalid " + std::string(kind) + " address in the EDIT of '" + path.substr(0, at) + "'");
        edit.insertAfter = kind == "AFTER";
        edit.from = static_cast<std::size_t>(first);
        edit.to = static_cast<std::size_t>(last);
        path.resize(at);
        return true;
    }
    return false;
}

}  // namespace

std::string replacementOfMarkedBlock(const std::string& body)
{
    const std::string s = "\n" + body;   // so a marker on the first line is found like any other
    constexpr std::string_view closeMarker = ">>>>>>> REPLACE";
    const std::size_t rep = markerLine(s, closeMarker, 0);
    if (rep == std::string::npos) return body;
    std::size_t sep = std::string::npos;   // the last separator before the closing marker
    for (std::size_t at = markerLine(s, "=======", 0); at != std::string::npos && at < rep; at = markerLine(s, "=======", at + 1)) sep = at;
    if (sep == std::string::npos) {
        // A typed edit can carry a SEARCH/REPLACE footer even when its body is plain replacement text.
        const auto first = s.find_first_not_of(" \t", rep + 1);
        const auto last = s.find_last_not_of(" \t\r\n");
        return std::string_view{s}.substr(first, last - first + 1) == closeMarker ? body.substr(0, rep) : body;
    }
    const std::size_t from = s.find('\n', sep + 1) + 1;   // the line after the separator (the separator ends before rep, so there is one)
    return from > rep ? std::string{} : s.substr(from, rep - from) + "\n";
}

// Edits instead of whole files: `=== EDIT: path ===` holding one or more `<<<<<<< SEARCH` / `=======` / `>>>>>>> REPLACE` blocks, applied to the files of the
// previous turn. Each SEARCH must match the current text exactly once. On success the result is the complete updated set of files; on failure the error
// says which edit did not apply, so the next turn can fix that or fall back to whole files.
std::expected<std::map<std::string, std::string>, std::string> applyEdits(const std::string& original, std::map<std::string, std::string> files, const std::set<std::string>& allowed,
           const FoldEchoes& echoes, std::size_t* echoesRemoved)
{
    const auto filtered = detail::filterReplyRows(original, echoes);
    if (echoesRemoved != nullptr) *echoesRemoved = filtered.removed;
    if (filtered.echoOnlySection) return std::unexpected(std::string{"an edit section contains only copied view rows"});
    const auto& reply = filtered.removed == 0 ? original : filtered.text;
    std::size_t pos = 0;
    int applied = 0;
    std::map<std::string, std::vector<LineEdit>> pending;   // line edits per file, applied together, highest line first
    std::set<std::string> searched;                          // files that had search edits: a file takes one kind of edit per reply
    for (;;) {
        const auto start = reply.find("=== EDIT:", pos);
        if (start == std::string::npos) break;
        const auto nameEnd = reply.find("===", start + 9);
        if (nameEnd == std::string::npos) { return std::unexpected(std::string{"an EDIT header has no closing ==="}); }
        std::string path = reply.substr(start + 9, nameEnd - start - 9);
        path.erase(0, path.find_first_not_of(" \t"));
        path.erase(path.find_last_not_of(" \t\r\n") + 1);
        std::size_t end = reply.find("=== END EDIT ===", nameEnd);
        const std::size_t nextEdit = reply.find("=== EDIT:", nameEnd);
        if (end == std::string::npos || (nextEdit != std::string::npos && nextEdit < end)) end = nextEdit == std::string::npos ? reply.size() : nextEdit;
        const std::string body = reply.substr(nameEnd + 3, end - nameEnd - 3);
        pos = end;
        LineEdit le;
        const auto lineSpec = parseLineSpec(path, le);
        if (!lineSpec) return std::unexpected(lineSpec.error());
        const bool byLines = *lineSpec;
        if (!allowed.count(path)) { return std::unexpected(std::string{"'" + path + "' is not one of the files you may write"}); }
        auto it = files.find(path);
        if (it == files.end()) { return std::unexpected(std::string{"there is no earlier version of '" + path + "' to edit: write the complete file"}); }
        std::string& text = it->second;
        if (byLines && searched.count(path)) { return std::unexpected(std::string{"'" + path + "' has both LINES and SEARCH edits: use one kind per file"}); }
        if (!byLines) { if (pending.count(path)) { return std::unexpected(std::string{"'" + path + "' has both LINES and SEARCH edits: use one kind per file"}); } searched.insert(path); }
        if (byLines) {   // collected now, applied together below against the numbering of the draft that was shown
            std::string repl = replacementOfMarkedBlock(body);
            if (!repl.empty() && repl.front() == '\n') repl.erase(0, 1);
            while (!repl.empty() && (repl.back() == '\n' || repl.back() == '\r')) repl.pop_back();
            le.text = stripNumbers(repl);
            pending[path].push_back(le);
            ++applied;
            continue;
        }
        std::size_t b = 0;
        for (;;) {
            const auto s0 = body.find("<<<<<<< SEARCH", b);
            if (s0 == std::string::npos) break;
            const auto repAt = markerLine(body, ">>>>>>> REPLACE", s0);
            std::vector<std::size_t> seps;
            for (auto at = markerLine(body, "=======", s0); at != std::string::npos && at < repAt; at = markerLine(body, "=======", at + 1)) seps.push_back(at);
            if (seps.empty() || repAt == std::string::npos) { return std::unexpected(std::string{"an edit block of '" + path + "' is not closed with ======= and >>>>>>> REPLACE"}); }
            const auto searchFrom = body.find('\n', s0) + 1;
            // The file's own lines may include `=======` (a merge conflict being resolved, tier 0 merge-conflict): of the separators, the last whose
            // SEARCH text is in the file is the real one.
            std::size_t sepAt = seps.back();
            for (auto at = seps.rbegin(); seps.size() > 1 && at != seps.rend(); ++at) {
                const std::string s = searchFrom <= *at ? body.substr(searchFrom, *at - searchFrom) : std::string{};
                if (!s.empty() && (text.contains(s) || text.contains(stripNumbers(s)) || findLoose(text, s).count == 1)) { sepAt = *at; break; }
            }
            std::string search = searchFrom <= sepAt ? body.substr(searchFrom, sepAt - searchFrom) : std::string{};
            const std::size_t replFrom = body.find('\n', sepAt + 1) == std::string::npos ? repAt : body.find('\n', sepAt + 1) + 1;
            std::string repl = replFrom <= repAt ? body.substr(replFrom, repAt - replFrom) : std::string{};
            b = repAt + 1;
            if (search.empty()) { return std::unexpected(std::string{"an edit of '" + path + "' has an empty SEARCH"}); }
            const std::string searchPlain = stripNumbers(search);
            auto at = text.contains(search) ? text.find(search) : text.find(searchPlain);
            if (searchPlain != search && !text.contains(search) && at != std::string::npos) search = searchPlain;
            if (at == std::string::npos) {
                // Tolerant: the same lines with other indentation or trailing spaces (a small model rarely copies whitespace exactly). One place only.
                const LooseMatch loose = findLoose(text, search);
                if (loose.count == 1) {   // whole lines are replaced: the new text keeps the line end the matched lines had (an empty one deletes them)
                    repl = shiftIndent(repl, leadingSpace(search.substr(search.find_first_not_of("\r\n") == std::string::npos ? 0 : search.find_first_not_of("\r\n"))),
                                       leadingSpace(text.substr(loose.from)));
                    if (!loose.dropped.empty()) {   // the start the SEARCH left out goes back on the replacement's first line, unless it is there already
                        const std::size_t first = repl.find_first_not_of(" \t\r\n");
                        if (first != std::string::npos && repl.compare(first, loose.dropped.size(), loose.dropped) != 0) repl.insert(first, loose.dropped);
                    }
                    const bool lineEnd = text[loose.to - 1] == '\n';
                    text.replace(loose.from, loose.to - loose.from, lineEnd && !repl.empty() && repl.back() != '\n' ? repl + "\n" : repl);
                    ++applied;
                    continue;
                }
                if (loose.count > 1) { return std::unexpected(std::string{"the SEARCH text in '" + path + "' appears more than once (ignoring indentation): include more lines so it matches one place"}); }
                return std::unexpected(std::string{"the SEARCH text in '" + path + "' does not appear in the file (first line: " + search.substr(0, search.find('\n')).substr(0, 80) + ")" + loose.hint});
            }
            if (text.find(search, at + 1) != std::string::npos) { return std::unexpected(std::string{"the SEARCH text in '" + path + "' appears more than once: include more lines so it matches one place"}); }
            text.replace(at, search.size(), repl);
            ++applied;
        }
    }
    for (auto& [path, edits] : pending) {   // highest line first, so earlier numbers stay valid
        std::vector<std::string> lines;
        {
            std::istringstream in(files[path]);
            for (std::string l; std::getline(in, l);) lines.push_back(l);
        }
        std::ranges::sort(edits, [](const LineEdit& a, const LineEdit& b) { return a.from > b.from; });
        std::size_t lastFrom = lines.size() + 2;
        for (const auto& e : edits) {
            const std::size_t lo = e.insertAfter ? e.from : e.from - (e.from ? 1 : 0), hi = e.insertAfter ? e.from : e.to;   // 0-based [lo, hi)
            if (e.from == 0 && !e.insertAfter) { return std::unexpected(std::string{"a LINES edit of '" + path + "' names line 0: lines start at 1"}); }
            if (hi > lines.size() || hi < lo) { return std::unexpected(std::string{"a LINES edit of '" + path + "' names lines " + std::to_string(e.from) + "-" + std::to_string(e.to) + " but the draft has " + std::to_string(lines.size()) + " lines"}); }
            if (hi > lastFrom - 1 + (e.insertAfter ? 1 : 0) && !e.insertAfter) { return std::unexpected(std::string{"two LINES edits of '" + path + "' overlap"}); }
            std::vector<std::string> repl;
            if (!e.text.empty()) { std::istringstream in(e.text); for (std::string l; std::getline(in, l);) repl.push_back(l); }
            lines.erase(lines.begin() + static_cast<long>(lo), lines.begin() + static_cast<long>(hi));
            lines.insert(lines.begin() + static_cast<long>(lo), repl.begin(), repl.end());
            lastFrom = lo + 1;
        }
        std::string joined;
        for (const auto& l : lines) joined += l + "\n";
        files[path] = joined;
    }
    if (!applied) { return std::unexpected(std::string{"the reply holds no edit blocks"}); }
    return files;
}

}  // namespace sub0canvas
