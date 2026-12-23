#include "sub0canvas/edits.hpp"
#include "sub0canvas/canvas.hpp"

#include "edit_apply.hpp"
#include "reply_rows.hpp"
#include "reply_framing.hpp"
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
        if (found == 1) m.hint = "; line " + std::to_string(at + 1) + " of the file is `" + scan::excerpt(have[at], 120) + "`: copy whole lines exactly as the file has them";
    }
    return m;
}

/// The offset of the newline that ends the line before the first line, at or after `from`, that starts with `marker` once its indentation is ignored
/// (a small model sometimes writes ` =======`); npos when there is none.
std::size_t markerLine(const std::string& body, std::string_view marker, std::size_t from)
{
    const auto at = detail::findReplyMarker(body, marker, from + 1);
    return at == body.npos ? body.npos : body.rfind('\n', at);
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

/// Whether the line of `text` at `at` ends in CR LF (the last line, which has no ending, goes by the one before it).
bool crlfAt(const std::string& text, std::size_t at)
{
    auto newline = text.find('\n', at);
    if (newline == std::string::npos) newline = text.rfind('\n');
    return newline != std::string::npos && newline > 0 && text[newline - 1] == '\r';
}

/// `repl` with each of its line ends written as CR LF: a reply's lines end in LF whatever the file's do.
std::string withCrlf(std::string_view repl)
{
    std::string out;
    out.reserve(repl.size() + repl.size() / 32);
    for (const char c : repl) {
        if (c == '\n' && (out.empty() || out.back() != '\r')) out += '\r';
        out += c;
    }
    return out;
}

// A typed line header uses the same address grammar as the transaction parser.
std::expected<bool, std::string> parseLineSpec(std::string& path, CanvasOp& edit)
{
    for (const std::string_view kind : {"LINES", "LINE", "AFTER"}) {
        const std::string field = " " + std::string(kind) + " ";
        const auto at = path.find(field);
        if (at == path.npos) continue;
        auto address = std::string_view(path).substr(at + field.size());
        const auto firstDigit = address.find_first_not_of(" \t");
        if (firstDigit != address.npos) address.remove_prefix(firstDigit);
        if (!detail::parseEditAddress(kind, address, edit.from, edit.to))
            return std::unexpected("invalid " + std::string(kind) + " address in the EDIT of '" + path.substr(0, at) + "'");
        edit.kind = kind == "AFTER" ? CanvasOp::Kind::insertAfter : CanvasOp::Kind::replaceLines;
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
namespace detail {

std::expected<std::map<std::string, std::string>, std::string> applyEditsFrom(const std::string& original, const TextOf& textOf, const std::set<std::string>& allowed,
           const FoldEchoes& echoes, std::size_t* echoesRemoved)
{
    std::map<std::string, std::string> files;   // the ones edited, as they stand
    auto frames = detail::frameReply(original);
    if (!frames) return std::unexpected(frames.error());
    if (std::ranges::any_of(*frames, [](const auto& frame) { return frame.kind == detail::ReplyKind::file; }))
        return std::unexpected(std::string{"a FILE cannot be applied as a SEARCH or line edit"});
    if (echoesRemoved != nullptr) *echoesRemoved = 0;
    int applied = 0;
    std::map<std::string, std::vector<CanvasOp>> pending;
    std::set<std::string> searched;
    for (const auto& frame : *frames) {
        if (frame.kind != detail::ReplyKind::edit) continue;
        if (frame.wrapped) return std::unexpected(std::string{"a FILE cannot be applied as a SEARCH or line edit"});
        std::string path(frame.head);

        CanvasOp le;
        const auto lineSpec = parseLineSpec(path, le);
        if (!lineSpec) return std::unexpected(lineSpec.error());
        const bool byLines = *lineSpec;
        if (!allowed.count(path)) { return std::unexpected(std::string{"'" + path + "' is not one of the files you may write"}); }
        auto it = files.find(path);
        if (it == files.end()) {
            const std::string* current = textOf(path);
            if (current == nullptr) { return std::unexpected(std::string{"there is no earlier version of '" + path + "' to edit: write the complete file"}); }
            it = files.emplace(path, *current).first;
        }
        const auto filtered = detail::filterReplyRows(frame.body, echoes, it->second, true);
        if (echoesRemoved != nullptr) *echoesRemoved += filtered.removed;
        if (filtered.echoOnlySection) return std::unexpected(std::string{"an edit section contains only copied view rows"});
        const std::string body = "\n" + (filtered.removed == 0 ? std::string(frame.body) : filtered.text);
        std::string& text = it->second;
        if (byLines && searched.count(path)) { return std::unexpected(std::string{"'" + path + "' has both LINES and SEARCH edits: use one kind per file"}); }
        if (!byLines) { if (pending.count(path)) { return std::unexpected(std::string{"'" + path + "' has both LINES and SEARCH edits: use one kind per file"}); } searched.insert(path); }
        if (byLines) {   // collected now, applied together below against the numbering of the draft that was shown
            std::string repl = replacementOfMarkedBlock(body);
            if (!repl.empty() && repl.front() == '\n') repl.erase(0, 1);
            while (!repl.empty() && (repl.back() == '\n' || repl.back() == '\r')) repl.pop_back();
            le.text = detail::stripRenderedNumbers(repl);
            pending[path].push_back(std::move(le));
            ++applied;
            continue;
        }
        std::size_t b = 0;
        for (;;) {
            const auto s0 = detail::findReplyMarker(body, "<<<<<<< SEARCH", b);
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
                if (!s.empty() && (text.contains(s) || text.contains(detail::stripRenderedNumbers(s)) || findLoose(text, s).count == 1)) { sepAt = *at; break; }
            }
            std::string search = searchFrom <= sepAt ? body.substr(searchFrom, sepAt - searchFrom) : std::string{};
            const std::size_t replFrom = body.find('\n', sepAt + 1) == std::string::npos ? repAt : body.find('\n', sepAt + 1) + 1;
            std::string repl = replFrom <= repAt ? detail::stripRenderedNumbers(std::string_view(body).substr(replFrom, repAt - replFrom)) : std::string{};
            b = repAt + 1;
            if (search.empty()) { return std::unexpected(std::string{"an edit of '" + path + "' has an empty SEARCH"}); }
            auto at = scan::findText(text, search);
            if (at == std::string::npos) {   // copied with the view's numbers: look for it without them
                std::string plain = detail::stripRenderedNumbers(search);
                if (plain != search && (at = scan::findText(text, plain)) != std::string::npos) search = std::move(plain);
            }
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
                    if (lineEnd && !repl.empty() && repl.back() != '\n') repl += '\n';
                    if (crlfAt(text, loose.from)) repl = withCrlf(repl);
                    text.replace(loose.from, loose.to - loose.from, repl);
                    ++applied;
                    continue;
                }
                if (loose.count > 1) { return std::unexpected(std::string{"the SEARCH text in '" + path + "' appears more than once (ignoring indentation): include more lines so it matches one place"}); }
                return std::unexpected(std::string{"the SEARCH text in '" + path + "' does not appear in the file (first line: " + scan::excerpt(search.substr(0, search.find('\n')), 80) + ")" + loose.hint});
            }
            if (scan::findText(text, search, at + 1) != std::string::npos) { return std::unexpected(std::string{"the SEARCH text in '" + path + "' appears more than once: include more lines so it matches one place"}); }
            if (crlfAt(text, at)) repl = withCrlf(repl);
            text.replace(at, search.size(), repl);
            ++applied;
        }
    }
    for (auto& [path, edits] : pending) {
        Canvas canvas;
        auto& text = files.at(path);
        canvas.addFile(path, std::move(text));
        const auto result = canvas.apply({path, 1, {}, std::move(edits)});
        if (!result.ok) return std::unexpected("edit of '" + path + "': " + result.error);
        text = canvas.text(path);
    }
    if (!applied) { return std::unexpected(std::string{"the reply holds no edit blocks"}); }
    return files;
}

}  // namespace detail

std::expected<std::map<std::string, std::string>, std::string> applyEdits(const std::string& reply, std::map<std::string, std::string> files,
                                                                          const std::set<std::string>& allowed, const FoldEchoes& echoes, std::size_t* echoesRemoved)
{
    auto edited = detail::applyEditsFrom(reply, [&](const std::string& path) {
        const auto it = files.find(path);
        return it == files.end() ? nullptr : &it->second;
    }, allowed, echoes, echoesRemoved);
    if (!edited) return std::unexpected(std::move(edited.error()));
    for (auto& [path, text] : *edited) files[path] = std::move(text);
    return files;
}

}  // namespace sub0canvas
